/*
 * AudioRush PSP v0.3
 * Homebrew rhythm-racer prototype for PSP / PSPSDK.
 *
 * Music files are loaded from the MUSIC folder.
 * Controls: D-pad / analog left-right, X confirm, O back, START pause.
 *
 * This is an original game inspired by music-racing mechanics.
 */
#include <pspkernel.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspctrl.h>
#include <pspaudio.h>
#include <pspmp3.h>
#include <psputility.h>
#include <pspiofilemgr.h>
#include <psptypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>

PSP_MODULE_INFO("AudioRush PSP", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER);
PSP_HEAP_SIZE_KB(-1024);

#define SCREEN_W 480
#define SCREEN_H 272
#define MAX_SONGS 128
#define MAX_BLOCKS 90
#define MENU_MAIN 0
#define MENU_TRACKS 1
#define MENU_OPTIONS 2
#define MENU_SCORES 3
#define GAME_PLAY 4
#define MP3_BUFFER_SIZE (16 * 1024)
#define PCM_BUFFER_SIZE (16 * 1152)
#define PI_F 3.14159265f

typedef struct {
    unsigned int color;
    float x, y, z;
} Vertex2D;

typedef struct {
    float lane;       /* -1, 0, +1 */
    float depth;      /* 0 near player, 1 horizon */
    int kind;         /* 0 collectible, 1 hazard */
    int active;
} GameBlock;

static unsigned int __attribute__((aligned(16))) guList[262144];
static unsigned char mp3Buffer[MP3_BUFFER_SIZE] __attribute__((aligned(64)));
static unsigned char pcmBuffer[PCM_BUFFER_SIZE] __attribute__((aligned(64)));

static char songNames[MAX_SONGS][256];
static int songCount = 0;
static int selectedSong = 0;
static int menuIndex = 0;
static int screen = MENU_MAIN;
static int running = 1;
static int paused = 0;
static int difficulty = 1;

static int mp3Fd = -1;
static int mp3Handle = -1;
static int mp3Done = 0;
static int audioChannel = -1;
static int audioRate = 44100;
static int audioChannels = 2;
static int audioSamplesPlayed = 0;
static float musicEnergy = 0.0f;
static float energySmooth = 0.0f;

static GameBlock blocks[MAX_BLOCKS];
static float playerLane = 0.0f;
static float targetLane = 0.0f;
static float trackOffset = 0.0f;
static float gameSpeed = 0.42f;
static int score = 0;
static int combo = 0;
static int bestCombo = 0;
static int misses = 0;
static int spawnClock = 0;
static int frameCount = 0;
static int previousButtons = 0;

static const char *menuLabels[] = {
    "START RIDE", "MUSIC LIBRARY", "DIFFICULTY", "HIGH SCORES", "EXIT"
};

static int justPressed(unsigned int buttons, unsigned int mask) {
    return ((buttons & mask) != 0) && ((previousButtons & mask) == 0);
}

static void drawQuad(float x1, float y1, float x2, float y2,
                     unsigned int color) {
    Vertex2D v[6] = {
        {color, x1, y1, 0}, {color, x2, y1, 0}, {color, x2, y2, 0},
        {color, x1, y1, 0}, {color, x2, y2, 0}, {color, x1, y2, 0}
    };
    sceGuDrawArray(GU_TRIANGLES,
        GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
        6, 0, v);
}

static void beginFrame(unsigned int clearColor) {
    sceGuStart(GU_DIRECT, guList);
    sceGuClearColor(clearColor);
    sceGuClear(GU_COLOR_BUFFER_BIT);
}

static void endFrame(void) {
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

static void initGraphics(void) {
    sceGuInit();
    sceGuStart(GU_DIRECT, guList);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, 512);
    sceGuDispBuffer(SCREEN_W, SCREEN_H, (void *)0x88000, 512);
    sceGuDepthBuffer((void *)0x110000, 512);
    sceGuOffset(2048 - SCREEN_W / 2, 2048 - SCREEN_H / 2);
    sceGuViewport(2048, 2048, SCREEN_W, SCREEN_H);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCREEN_W, SCREEN_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuFinish();
    sceGuSync(0, 0);
    sceGuDisplay(GU_TRUE);
}

static void scanMusic(void) {
    SceUID dir = sceIoDopen("ms0:/MUSIC");
    songCount = 0;
    if (dir < 0) return;

    SceIoDirent ent;
    memset(&ent, 0, sizeof(ent));
    while (songCount < MAX_SONGS && sceIoDread(dir, &ent) > 0) {
      if (!(ent.d_stat.st_attr & FIO_S_IFDIR)) {
            size_t len = strlen(ent.d_name);
            if (len > 4 && strcasecmp(ent.d_name + len - 4, ".mp3") == 0) {
                strncpy(songNames[songCount], ent.d_name,
                        sizeof(songNames[songCount]) - 1);
                songNames[songCount][sizeof(songNames[songCount]) - 1] = 0;
                songCount++;
            }
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(dir);
}

static void stopMusic(void) {
    if (audioChannel >= 0) {
        sceAudioSRCChRelease();
        audioChannel = -1;
    }
    if (mp3Handle >= 0) {
        sceMp3ReleaseMp3Handle(mp3Handle);
        mp3Handle = -1;
    }
    if (mp3Fd >= 0) {
        sceIoClose(mp3Fd);
        mp3Fd = -1;
    }
    mp3Done = 1;
    musicEnergy = 0.0f;
    energySmooth = 0.0f;
    audioSamplesPlayed = 0;
}

static int refillMp3(void) {
    unsigned char *dst = NULL;
    SceInt32 writeBytes = 0;
    SceInt32 readPos = 0;
    int r = sceMp3GetInfoToAddStreamData(mp3Handle, &dst,
                                          &writeBytes, &readPos);
    if (r < 0 || writeBytes == 0) return 0;
    if (sceIoLseek32(mp3Fd, readPos, PSP_SEEK_SET) < 0) return 0;
    int got = sceIoRead(mp3Fd, dst, writeBytes);
    if (got <= 0) return 0;
    if (sceMp3NotifyAddStreamData(mp3Handle, got) < 0) return 0;
    return 1;
}

static int startMusic(int index) {
    stopMusic();
    if (index < 0 || index >= songCount) return 0;

    char path[320];
    snprintf(path, sizeof(path), "ms0:/MUSIC/%s", songNames[index]);
    mp3Fd = sceIoOpen(path, PSP_O_RDONLY, 0777);
    if (mp3Fd < 0) return 0;

    SceOff fileEnd = sceIoLseek(mp3Fd, 0, PSP_SEEK_END);
    sceIoLseek(mp3Fd, 0, PSP_SEEK_SET);
    if (fileEnd <= 0) { stopMusic(); return 0; }

    SceMp3InitArg args;
    memset(&args, 0, sizeof(args));
    args.mp3StreamStart = 0;
    args.mp3StreamEnd = fileEnd;
    args.mp3Buf = mp3Buffer;
    args.mp3BufSize = sizeof(mp3Buffer);
    args.pcmBuf = pcmBuffer;
    args.pcmBufSize = sizeof(pcmBuffer);

    mp3Handle = sceMp3ReserveMp3Handle(&args);
    if (mp3Handle < 0) { mp3Handle = -1; stopMusic(); return 0; }

    if (!refillMp3() || sceMp3Init(mp3Handle) < 0) {
        stopMusic();
        return 0;
    }

    audioRate = sceMp3GetSamplingRate(mp3Handle);
    audioChannels = sceMp3GetMp3ChannelNum(mp3Handle);
    if (audioRate <= 0 || (audioChannels != 1 && audioChannels != 2)) {
        stopMusic();
        return 0;
    }
    mp3Done = 0;
    return 1;
}

static void updateMusic(void) {
    if (mp3Handle < 0 || mp3Done || paused) return;

    if (sceMp3CheckStreamDataNeeded(mp3Handle) > 0)
        refillMp3();

    SceShort16 *pcm = NULL;
    int bytes = sceMp3Decode(mp3Handle, &pcm);
    if (bytes <= 0) {
        mp3Done = 1;
        musicEnergy = 0.0f;
        return;
    }

    int count = bytes / sizeof(SceShort16);
    float sum = 0.0f;
    for (int i = 0; i < count; i++) {
        float s = pcm[i] / 32768.0f;
        sum += s * s;
    }
    if (count > 0) musicEnergy = sqrtf(sum / count);
    energySmooth = energySmooth * 0.78f + musicEnergy * 0.22f;

    if (audioChannel < 0) {
        int samplesPerChannel = bytes / (sizeof(SceShort16) * audioChannels);
        audioChannel = sceAudioSRCChReserve(samplesPerChannel,
                                             audioRate, audioChannels);
    }
    if (audioChannel >= 0)
        sceAudioSRCOutputBlocking(PSP_AUDIO_VOLUME_MAX, pcm);

    audioSamplesPlayed += count / audioChannels;
}

static void addBlock(void) {
    for (int i = 0; i < MAX_BLOCKS; i++) {
        if (!blocks[i].active) {
            blocks[i].active = 1;
            blocks[i].lane = (float)(rand() % 3 - 1);
            blocks[i].depth = 1.0f;
            /* Stronger peaks produce more hazards, quieter sections more pickups. */
            float hazardChance = difficulty == 2 ? 0.42f :
                                 difficulty == 0 ? 0.16f : 0.28f;
            blocks[i].kind = ((float)rand() / RAND_MAX < hazardChance) ? 1 : 0;
            return;
        }
    }
}

static void resetGame(void) {
    for (int i = 0; i < MAX_BLOCKS; i++) blocks[i].active = 0;
    playerLane = 0.0f;
    targetLane = 0.0f;
    trackOffset = 0.0f;
    score = combo = bestCombo = misses = spawnClock = frameCount = 0;
    paused = 0;
    if (mp3Handle < 0 || mp3Done) startMusic(selectedSong);
}

static void updateGame(void) {
    SceCtrlData pad;
    sceCtrlReadBufferPositive(&pad, 1);

    if (justPressed(pad.Buttons, PSP_CTRL_START)) paused = !paused;
    if (justPressed(pad.Buttons, PSP_CTRL_CIRCLE)) {
        screen = MENU_MAIN;
        paused = 0;
        return;
    }

    if (paused) {
        previousButtons = pad.Buttons;
        return;
    }

    if (pad.Lx < 95 || (pad.Buttons & PSP_CTRL_LEFT))
        targetLane = -1.0f;
    else if (pad.Lx > 160 || (pad.Buttons & PSP_CTRL_RIGHT))
        targetLane = 1.0f;
    else if (pad.Buttons & PSP_CTRL_DOWN)
        targetLane = 0.0f;

    playerLane += (targetLane - playerLane) * 0.22f;

    updateMusic();

    float baseSpeed = difficulty == 0 ? 0.30f :
                      difficulty == 2 ? 0.54f : 0.42f;
    gameSpeed = baseSpeed + fminf(energySmooth * 1.8f, 0.28f);
    trackOffset += gameSpeed;

    spawnClock++;
    int spawnEvery = difficulty == 0 ? 42 : difficulty == 2 ? 24 : 32;
    /* Audio energy modulates spawn cadence; don't stop spawning in quiet parts. */
    if (spawnClock >= spawnEvery - (int)(fminf(energySmooth * 40.0f, 8.0f))) {
        spawnClock = 0;
        addBlock();
    }

    for (int i = 0; i < MAX_BLOCKS; i++) {
        if (!blocks[i].active) continue;
        blocks[i].depth -= gameSpeed * 0.0030f;

        if (blocks[i].depth <= 0.035f) {
            if (fabsf(blocks[i].lane - playerLane) < 0.48f) {
                if (blocks[i].kind == 0) {
                    score += 100 * (combo + 1);
                    combo++;
                    if (combo > bestCombo) bestCombo = combo;
                } else {
                    score = score > 75 ? score - 75 : 0;
                    combo = 0;
                    misses++;
                }
            } else if (blocks[i].kind == 0) {
                combo = 0;
                misses++;
            }
            blocks[i].active = 0;
        }
    }

    frameCount++;
    previousButtons = pad.Buttons;
}

static void drawTrack(void) {
    beginFrame(0xFF080018);

    /* Star-like background bars */
    for (int i = 0; i < 18; i++) {
        float y = fmodf((float)(i * 19) + trackOffset * 1.9f, 272.0f);
        drawQuad(0, y, 480, y + 1.0f, 0xFF17102C);
    }

    /* Perspective road */
    drawQuad(80, 30, 400, 272, 0xFF201039);
    drawQuad(77, 30, 82, 272, 0xFFFF20D0);
    drawQuad(398, 30, 403, 272, 0xFFFF20D0);

    /* Lane separators with moving dash pattern */
    for (int lane = 0; lane < 2; lane++) {
        float x = 186.0f + lane * 106.0f;
        for (int j = 0; j < 11; j++) {
            float y = fmodf((float)(j * 27) + trackOffset * 2.7f, 270.0f);
            drawQuad(x, y, x + 2, y + 12, 0xFF7650A8);
        }
    }

    /* Horizontal perspective markers */
    for (int j = 0; j < 12; j++) {
        float y = fmodf((float)(j * 25) + trackOffset * 2.3f, 270.0f);
        drawQuad(82, y, 398, y + 1.3f, 0xFF39205C);
    }

    /* Blocks */
    for (int i = 0; i < MAX_BLOCKS; i++) {
        if (!blocks[i].active) continue;
        float z = 1.0f - blocks[i].depth;
        float y = 42.0f + z * 205.0f;
        float size = 7.0f + z * 22.0f;
        float cx = 240.0f + blocks[i].lane * (42.0f + z * 62.0f);
        unsigned int c = blocks[i].kind == 0 ? 0xFF00E8FF : 0xFFFF356F;
        drawQuad(cx - size, y - size, cx + size, y + size, c);
        drawQuad(cx - size * 0.55f, y - size * 0.55f,
                 cx + size * 0.55f, y + size * 0.55f, 0xFFFFFFFF);
    }

    /* Player craft */
    float px = 240.0f + playerLane * 104.0f;
    drawQuad(px - 15, 225, px + 15, 247, 0xFF00E8FF);
    drawQuad(px - 7, 211, px + 7, 231, 0xFFFFFFFF);
    drawQuad(px - 22, 242, px + 22, 247, 0xFFFF35C8);

    endFrame();
}

static void drawHud(void) {
    pspDebugScreenSetXY(1, 1);
    pspDebugScreenSetTextColor(0xFFFFFFFF);
    printf("SCORE %d   COMBO x%d   BEST %d", score, combo + 1, bestCombo);
    pspDebugScreenSetXY(1, 2);
    printf("ENERGY %.3f  MISSES %d", energySmooth, misses);
    pspDebugScreenSetXY(1, 31);
    printf("STICK/LEFT/RIGHT: MOVE   DOWN: CENTER   START: PAUSE   O: MENU");
    if (paused) {
        pspDebugScreenSetXY(17, 15);
        pspDebugScreenSetTextColor(0xFF00FFFF);
        printf("PAUSED - PRESS START");
    }
}

static void drawMenuHeader(const char *subtitle) {
    pspDebugScreenSetTextColor(0xFF40FFFF);
    printf("================================================\n");
    printf("                 AUDIO RUSH PSP                 \n");
    printf("================================================\n");
    pspDebugScreenSetTextColor(0xFFFFFFFF);
    printf("  %s\n\n", subtitle);
}

static void drawMainMenu(void) {
    pspDebugScreenClear();
    drawMenuHeader("MUSIC-DRIVEN NEON RACING");
    for (int i = 0; i < 5; i++) {
        pspDebugScreenSetTextColor(i == menuIndex ? 0xFF00FFFF : 0xFFAAAAAA);
        printf("       %c %s", i == menuIndex ? '>' : ' ', menuLabels[i]);
        if (i == 2) {
            printf("   [%s]", difficulty == 0 ? "EASY" :
                   difficulty == 1 ? "NORMAL" : "HARD");
        }
        printf("\n");
    }
    pspDebugScreenSetTextColor(0xFFFFFFFF);
    printf("\n  MP3 TRACKS FOUND: %d\n", songCount);
    printf("  FOLDER: ms0:/MUSIC/\n\n");
    printf("  UP/DOWN: SELECT   LEFT/RIGHT: DIFFICULTY\n");
    printf("  X: CONFIRM\n");
}

static void drawTrackMenu(void) {
    pspDebugScreenClear();
    drawMenuHeader("MUSIC LIBRARY");
    if (songCount == 0) {
        pspDebugScreenSetTextColor(0xFFFF8080);
        printf("  No MP3 files found in ms0:/MUSIC/\n");
    } else {
        int first = selectedSong - 5;
        if (first < 0) first = 0;
        int last = first + 10;
        if (last > songCount) last = songCount;
        for (int i = first; i < last; i++) {
            pspDebugScreenSetTextColor(i == selectedSong ? 0xFF00FFFF : 0xFFAAAAAA);
            printf("  %c %s\n", i == selectedSong ? '>' : ' ', songNames[i]);
        }
        pspDebugScreenSetTextColor(0xFFFFFFFF);
        printf("\n  SELECTED: %d / %d\n", selectedSong + 1, songCount);
        printf("  X: START THIS TRACK\n");
    }
    pspDebugScreenSetTextColor(0xFFFFFFFF);
    printf("  UP/DOWN: BROWSE   O: BACK\n");
}

static void drawOptions(void) {
    pspDebugScreenClear();
    drawMenuHeader("DIFFICULTY");
    printf("  LEFT / RIGHT TO CHANGE\n\n");
    printf("       %s\n\n", difficulty == 0 ? "EASY" :
           difficulty == 1 ? "NORMAL" : "HARD");
    printf("  EASY: slower track, fewer blocks\n");
    printf("  NORMAL: balanced\n");
    printf("  HARD: faster track, denser patterns\n\n");
    printf("  O: BACK\n");
}

static void drawScores(void) {
    pspDebugScreenClear();
    drawMenuHeader("SESSION RECORD");
    printf("  LAST SCORE: %d\n", score);
    printf("  BEST COMBO: %d\n", bestCombo);
    printf("  MISSES: %d\n\n", misses);
    printf("  Persistent save-data records will be added\n");
    printf("  after gameplay tuning.\n\n");
    printf("  O: BACK\n");
}

int main(void) {
    SceCtrlData pad;

    pspDebugScreenInit();
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    initGraphics();

    sceUtilityLoadModule(PSP_MODULE_AV_AVCODEC);
    sceUtilityLoadModule(PSP_MODULE_AV_MP3);
    if (sceMp3InitResource() < 0) {
        pspDebugScreenSetTextColor(0xFFFF8080);
        printf("Could not initialize PSP MP3 decoder.\n");
        sceKernelSleepThread();
        sceKernelExitGame();
        return 0;
    }

    srand(0xA0D10);
    scanMusic();

    while (running) {
        sceCtrlReadBufferPositive(&pad, 1);
        unsigned int b = pad.Buttons;

        if (screen == MENU_MAIN) {
            if (justPressed(b, PSP_CTRL_UP)) menuIndex = (menuIndex + 4) % 5;
            if (justPressed(b, PSP_CTRL_DOWN)) menuIndex = (menuIndex + 1) % 5;

            if (justPressed(b, PSP_CTRL_LEFT) && menuIndex == 2)
                difficulty = (difficulty + 2) % 3;
            if (justPressed(b, PSP_CTRL_RIGHT) && menuIndex == 2)
                difficulty = (difficulty + 1) % 3;

            if (justPressed(b, PSP_CTRL_CROSS)) {
                if (menuIndex == 0) {
                    if (songCount > 0) {
                        if (mp3Handle < 0 || mp3Done) startMusic(selectedSong);
                        resetGame();
                        screen = GAME_PLAY;
                    } else screen = MENU_TRACKS;
                } else if (menuIndex == 1) {
                    scanMusic();
                    screen = MENU_TRACKS;
                } else if (menuIndex == 2) {
                    difficulty = (difficulty + 1) % 3;
                } else if (menuIndex == 3) {
                    screen = MENU_SCORES;
                } else {
                    running = 0;
                }
            }
            drawMainMenu();
        }
        else if (screen == MENU_TRACKS) {
            if (songCount > 0 && justPressed(b, PSP_CTRL_UP) && selectedSong > 0)
                selectedSong--;
            if (songCount > 0 && justPressed(b, PSP_CTRL_DOWN) && selectedSong < songCount - 1)
                selectedSong++;
            if (justPressed(b, PSP_CTRL_CROSS)) {
                if (startMusic(selectedSong)) {
                    resetGame();
                    screen = GAME_PLAY;
                }
            }
            if (justPressed(b, PSP_CTRL_CIRCLE)) screen = MENU_MAIN;
            drawTrackMenu();
        }
        else if (screen == MENU_OPTIONS) {
            if (justPressed(b, PSP_CTRL_LEFT)) difficulty = (difficulty + 2) % 3;
            if (justPressed(b, PSP_CTRL_RIGHT)) difficulty = (difficulty + 1) % 3;
            if (justPressed(b, PSP_CTRL_CIRCLE)) screen = MENU_MAIN;
            drawOptions();
        }
        else if (screen == MENU_SCORES) {
            if (justPressed(b, PSP_CTRL_CIRCLE)) screen = MENU_MAIN;
            drawScores();
        }
        else if (screen == GAME_PLAY) {
            updateGame();
            drawTrack();
            pspDebugScreenSetXY(1, 1);
            drawHud();
            if (mp3Done && mp3Handle >= 0) {
                pspDebugScreenSetXY(15, 15);
                pspDebugScreenSetTextColor(0xFFFFFF00);
                printf("TRACK ENDED - PRESS O FOR MENU");
            }
        }

        previousButtons = b;
        sceDisplayWaitVblankStart();
    }

    stopMusic();
    sceMp3TermResource();
    sceGuTerm();
    sceKernelExitGame();
    return 0;
}
