#include <stdint.h>

#define PPU_CTRL    (*(volatile uint8_t*)0x2000)
#define PPU_MASK    (*(volatile uint8_t*)0x2001)
#define PPU_STATUS  (*(volatile uint8_t*)0x2002)
#define PPU_SCROLL  (*(volatile uint8_t*)0x2005)
#define PPU_ADDR    (*(volatile uint8_t*)0x2006)
#define PPU_DATA    (*(volatile uint8_t*)0x2007)

#define BTN_A       0x80
#define BTN_B       0x40
#define BTN_SELECT  0x20
#define BTN_START   0x10
#define BTN_UP      0x08
#define BTN_DOWN    0x04
#define BTN_LEFT    0x02
#define BTN_RIGHT   0x01

#define MAX_GOLD          5
#define MAX_ENEMIES       4
#define MAX_ACTIVE_LIVES  3
#define BONUS_LIVES_AMT   2

/* 12.5 seconds: 750 frames at 60Hz (NTSC), 625 frames at 50Hz (PAL/Dendy) */
#define FRAMES_12_5S_NTSC 750u
#define FRAMES_12_5S_PAL  625u

/* ============================================================================
 * CHAMELEON EVOLUTION PROFILE PER TARGET SYSTEM
 * ============================================================================ */
#if defined(TARGET_FDS)
    #define CHAMELEON_FORM_NAME  "FORM: FDS-DISK"
    #define ACTIVE_GOLD_COUNT    5
    #define ACTIVE_ENEMY_COUNT   3
    #define START_LIVES          3
    #define START_STACK          3
    #define MAX_STACK_CAP        120
    #define BASE_MOVE_STEP       2
    #define SCORE_PER_GOLD       15
    #define CHAMELEON_PAL_ROW    0
    #define BONUS_TONE_BYTE      0x9E
#elif defined(TARGET_FAMICOM)
    #define CHAMELEON_FORM_NAME  "FORM: FC-MIC60"
    #define ACTIVE_GOLD_COUNT    4
    #define ACTIVE_ENEMY_COUNT   4
    #define START_LIVES          3
    #define START_STACK          2
    #define MAX_STACK_CAP        99
    #define BASE_MOVE_STEP       2
    #define SCORE_PER_GOLD       10
    #define CHAMELEON_PAL_ROW    1
    #define BONUS_TONE_BYTE      0x9C
#elif defined(TARGET_NES60P)
    #define CHAMELEON_FORM_NAME  "FORM: NES60P-CLONE"
    #define ACTIVE_GOLD_COUNT    4
    #define ACTIVE_ENEMY_COUNT   3
    #define START_LIVES          3
    #define START_STACK          2
    #define MAX_STACK_CAP        99
    #define BASE_MOVE_STEP       2
    #define SCORE_PER_GOLD       10
    #define CHAMELEON_PAL_ROW    2
    #define BONUS_TONE_BYTE      0x5C
#else
    /* TARGET_NES (72-Pin NTSC/PAL Adaptive) */
    #define CHAMELEON_FORM_NAME  "FORM: NES72-SYNC"
    #define ACTIVE_GOLD_COUNT    4
    #define ACTIVE_ENEMY_COUNT   4
    #define START_LIVES          3
    #define START_STACK          2
    #define MAX_STACK_CAP        99
    #define BASE_MOVE_STEP       2
    #define SCORE_PER_GOLD       10
    #define CHAMELEON_PAL_ROW    0
    #define BONUS_TONE_BYTE      0x9C
#endif

extern uint8_t OAM_BUF[256];
extern void __fastcall__ wait_vblank(void);
extern void __fastcall__ oam_dma(void);
extern uint8_t __fastcall__ read_joy1(void);
extern uint8_t __fastcall__ read_famicom_mic(void);
extern void __fastcall__ apu_play_tone(uint8_t vol_duty);
extern uint8_t __fastcall__ detect_tv_system(void);

typedef enum {
    STATE_TITLE = 0,
    STATE_PLAYING,
    STATE_PAUSED,
    STATE_GAMEOVER
} GameState;

typedef struct {
    uint8_t x;
    uint8_t y;
    int8_t  vx;
    int8_t  vy;
    uint8_t active;
} Entity;

static GameState state = STATE_TITLE;
static uint8_t   theme_idx = CHAMELEON_PAL_ROW;
static uint8_t   is_pal_system = 0;

static uint8_t   player_x = 120;
static uint8_t   player_y = 120;
static uint8_t   lives = START_LIVES;
static uint8_t   life_stack = START_STACK;
static uint16_t  score = 0;
static uint16_t  session_best = 0;
static uint8_t   difficulty = 1;
static uint8_t   invuln_timer = 0;
static uint8_t   bonus_banner_timer = 0;
static uint8_t   mic_gust_timer = 0;
static uint16_t  life_timer_frames = 0;
static uint8_t   frame_counter = 0;
static uint16_t  rng_seed = 0xACE1;

static Entity golds[MAX_GOLD];
static Entity enemies[MAX_ENEMIES];

/* Chameleon Palette Sets (Adapt initial look to target hardware) */
static const uint8_t PALETTES[3][32] = {
    /* 0: Sky & Gold (FDS / NES Default) */
    {
        0x21, 0x28, 0x18, 0x0F,  0x21, 0x2A, 0x1A, 0x09,
        0x21, 0x30, 0x10, 0x00,  0x21, 0x16, 0x27, 0x0F,
        0x21, 0x28, 0x37, 0x0F,  0x21, 0x27, 0x38, 0x17,
        0x21, 0x16, 0x26, 0x0F,  0x21, 0x30, 0x21, 0x0F
    },
    /* 1: Warm Amber (Famicom / Sunset Form) */
    {
        0x17, 0x28, 0x38, 0x0F,  0x17, 0x27, 0x17, 0x07,
        0x17, 0x30, 0x20, 0x00,  0x17, 0x15, 0x25, 0x0F,
        0x17, 0x28, 0x38, 0x0F,  0x17, 0x37, 0x27, 0x17,
        0x17, 0x15, 0x26, 0x0F,  0x17, 0x30, 0x28, 0x0F
    },
    /* 2: High-Contrast Clone (NES60P Form) */
    {
        0x0F, 0x2A, 0x1A, 0x0F,  0x0F, 0x21, 0x11, 0x01,
        0x0F, 0x30, 0x10, 0x00,  0x0F, 0x16, 0x26, 0x0F,
        0x0F, 0x28, 0x38, 0x0F,  0x0F, 0x27, 0x37, 0x17,
        0x0F, 0x16, 0x25, 0x0F,  0x0F, 0x3C, 0x2C, 0x0F
    }
};

static uint16_t get_12_5s_frames(void) {
#if defined(TARGET_NES60P)
    return FRAMES_12_5S_PAL;
#elif defined(TARGET_NES)
    return is_pal_system ? FRAMES_12_5S_PAL : FRAMES_12_5S_NTSC;
#else
    return FRAMES_12_5S_NTSC;
#endif
}

static uint8_t next_rng(void) {
    rng_seed ^= rng_seed << 7;
    rng_seed ^= rng_seed >> 9;
    rng_seed ^= rng_seed << 8;
    return (uint8_t)(rng_seed & 0xFF);
}

static void apply_palette(void) {
    uint8_t i;
    (void)PPU_STATUS;
    PPU_ADDR = 0x3F;
    PPU_ADDR = 0x00;
    for (i = 0; i < 32; ++i) {
        PPU_DATA = PALETTES[theme_idx][i];
    }
}

static void draw_text(uint8_t col, uint8_t row, const char* str) {
    uint16_t addr = 0x2000 + ((uint16_t)row << 5) + col;
    (void)PPU_STATUS;
    PPU_ADDR = (uint8_t)(addr >> 8);
    PPU_ADDR = (uint8_t)(addr & 0xFF);
    while (*str) {
        PPU_DATA = (uint8_t)(*str++);
    }
}

static void draw_number(uint8_t col, uint8_t row, uint16_t val) {
    char buf[6];
    uint8_t i = 5;
    buf[5] = '\0';
    while (i > 0) {
        --i;
        buf[i] = (char)('0' + (val % 10));
        val /= 10;
    }
    draw_text(col, row, buf);
}

static void draw_2digit(uint8_t col, uint8_t row, uint8_t val) {
    char buf[3];
    buf[0] = (char)('0' + ((val / 10) % 10));
    buf[1] = (char)('0' + (val % 10));
    buf[2] = '\0';
    draw_text(col, row, buf);
}

static void clear_nametable(void) {
    uint16_t i;
    (void)PPU_STATUS;
    PPU_ADDR = 0x20;
    PPU_ADDR = 0x00;
    for (i = 0; i < 960; ++i) {
        PPU_DATA = 0x00;
    }
    for (i = 0; i < 64; ++i) {
        PPU_DATA = 0x00;
    }
}

static void draw_border_hive(void) {
    uint8_t x;
    (void)PPU_STATUS;
    PPU_ADDR = 0x20;
    PPU_ADDR = 0x60;
    for (x = 0; x < 32; ++x) PPU_DATA = 0x06;

    (void)PPU_STATUS;
    PPU_ADDR = 0x23;
    PPU_ADDR = 0x60;
    for (x = 0; x < 32; ++x) PPU_DATA = 0x06;
}

static void add_lives_to_stack(uint8_t amount) {
    while (amount > 0) {
        if (lives < MAX_ACTIVE_LIVES) {
            ++lives;
        } else if (life_stack < MAX_STACK_CAP) {
            ++life_stack;
        }
        --amount;
    }
}

static uint8_t consume_life_or_stack(void) {
    if (lives > 1) {
        --lives;
        return 1;
    }
    if (life_stack > 0) {
        --life_stack;
        lives = 1;
        return 1;
    }
    lives = 0;
    return 0;
}

static void spawn_gold(uint8_t idx) {
    golds[idx].x = 24 + (next_rng() % 200);
    golds[idx].y = 44 + (next_rng() % 156);
    golds[idx].active = 1;
}

static void spawn_enemy(uint8_t idx) {
    int8_t spd = (int8_t)(1 + (difficulty >> 2));
    if (spd > 3) spd = 3;
    enemies[idx].x = (idx & 1) ? 224 : 24;
    enemies[idx].y = 48 + (next_rng() % 148);
    enemies[idx].vx = (idx & 1) ? -spd : spd;
    enemies[idx].vy = (next_rng() & 1) ? 1 : -1;
    enemies[idx].active = 1;
}

static void reset_session(void) {
    uint8_t i;
    player_x = 120;
    player_y = 120;
    lives = START_LIVES;
    life_stack = START_STACK;
    score = 0;
    difficulty = 1;
    invuln_timer = 60;
    bonus_banner_timer = 0;
    mic_gust_timer = 0;
    life_timer_frames = 0;

    for (i = 0; i < MAX_GOLD; ++i) {
        golds[i].active = 0;
    }
    for (i = 0; i < ACTIVE_GOLD_COUNT; ++i) {
        spawn_gold(i);
    }

    for (i = 0; i < MAX_ENEMIES; ++i) {
        enemies[i].active = 0;
    }
    for (i = 0; i < ACTIVE_ENEMY_COUNT; ++i) {
        spawn_enemy(i);
    }
}

static void render_hud_static(void) {
    PPU_MASK = 0x00;
    clear_nametable();
    apply_palette();
    draw_border_hive();

    if (state == STATE_TITLE) {
        draw_text(6, 7,  "BEE GOLD COLLECTOR");
        draw_text(7, 9,  CHAMELEON_FORM_NAME);
        draw_text(9, 13, "PRESS START");
        draw_text(5, 16, "EVERY 12.5S: +2 LIVES");
        draw_text(6, 18, "B: MORPH PALETTE");
#ifdef TARGET_FAMICOM
        draw_text(5, 20, "MIC BLOW: GUST PUSH");
#endif
    } else if (state == STATE_PLAYING) {
        draw_text(2, 1,  "SCORE:");
        draw_text(14, 1, "STACK:");
        draw_text(23, 1, "LIVES:");
    } else if (state == STATE_PAUSED) {
        draw_text(9, 11, "GAME PAUSED");
        draw_text(6, 14, "B: PALETTE  START: PLAY");
    } else if (state == STATE_GAMEOVER) {
        draw_text(10, 10, "GAME OVER");
        draw_text(8, 13,  "SCORE:");
        draw_number(15, 13, score);
        draw_text(8, 15,  "BEST:");
        draw_number(15, 15, session_best);
        draw_text(9, 19,  "PRESS START");
    }

    PPU_SCROLL = 0x00;
    PPU_SCROLL = 0x00;
    PPU_MASK = 0x1E;
}

static uint8_t check_aabb(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2) {
    uint8_t dx = (x1 > x2) ? (x1 - x2) : (x2 - x1);
    uint8_t dy = (y1 > y2) ? (y1 - y2) : (y2 - y1);
    return (dx < 8 && dy < 8);
}

static void update_sprites(void) {
    uint8_t oam_idx = 0;
    uint8_t i;
    uint8_t shown_hearts = (lives > MAX_ACTIVE_LIVES) ? MAX_ACTIVE_LIVES : lives;

    for (i = 0; i < 64; ++i) {
        OAM_BUF[i * 4] = 0xFF;
    }

    if (state != STATE_PLAYING) return;

    /* Player Bee */
    if ((invuln_timer == 0) || (frame_counter & 0x02)) {
        OAM_BUF[oam_idx++] = player_y;
        OAM_BUF[oam_idx++] = (frame_counter & 0x04) ? 0x01 : 0x02;
        OAM_BUF[oam_idx++] = 0x00;
        OAM_BUF[oam_idx++] = player_x;
    }

    /* Active Hearts */
    for (i = 0; i < shown_hearts; ++i) {
        OAM_BUF[oam_idx++] = 14;
        OAM_BUF[oam_idx++] = 0x05;
        OAM_BUF[oam_idx++] = 0x02;
        OAM_BUF[oam_idx++] = 224 + (i * 9);
    }

    /* Life Stack Badge */
    if (life_stack > 0) {
        OAM_BUF[oam_idx++] = 14;
        OAM_BUF[oam_idx++] = 0x07;
        OAM_BUF[oam_idx++] = 0x01;
        OAM_BUF[oam_idx++] = 160;
    }

    /* Gold Nuggets */
    for (i = 0; i < ACTIVE_GOLD_COUNT; ++i) {
        if (golds[i].active) {
            OAM_BUF[oam_idx++] = golds[i].y;
            OAM_BUF[oam_idx++] = 0x03;
            OAM_BUF[oam_idx++] = 0x01;
            OAM_BUF[oam_idx++] = golds[i].x;
        }
    }

    /* Hornet Enemies */
    for (i = 0; i < ACTIVE_ENEMY_COUNT; ++i) {
        if (enemies[i].active) {
            OAM_BUF[oam_idx++] = enemies[i].y;
            OAM_BUF[oam_idx++] = 0x04;
            OAM_BUF[oam_idx++] = 0x02;
            OAM_BUF[oam_idx++] = enemies[i].x;
        }
    }
}

static void update_gameplay(uint8_t joy) {
    uint8_t i;
    uint8_t move_step = BASE_MOVE_STEP;
    uint16_t bonus_interval = get_12_5s_frames();

#ifdef TARGET_NES
    if (is_pal_system && (frame_counter % 5 == 0)) {
        move_step = BASE_MOVE_STEP + 1;
    }
#endif

    if ((joy & BTN_LEFT)  && player_x > 12)  player_x -= move_step;
    if ((joy & BTN_RIGHT) && player_x < 236) player_x += move_step;
    if ((joy & BTN_UP)    && player_y > 34)  player_y -= move_step;
    if ((joy & BTN_DOWN)  && player_y < 204) player_y += move_step;

#ifdef TARGET_FAMICOM
    if (read_famicom_mic() && mic_gust_timer == 0) {
        mic_gust_timer = 30;
        apu_play_tone(0x98);
        for (i = 0; i < ACTIVE_ENEMY_COUNT; ++i) {
            enemies[i].vx = -enemies[i].vx;
            enemies[i].vy = -enemies[i].vy;
        }
    }
#endif
    if (mic_gust_timer > 0) --mic_gust_timer;
    if (invuln_timer > 0) --invuln_timer;

    /* Every 12.5 seconds: grant +2 lives into active/stack */
    ++life_timer_frames;
    if (life_timer_frames >= bonus_interval) {
        life_timer_frames = 0;
        add_lives_to_stack(BONUS_LIVES_AMT);
        bonus_banner_timer = 45;
        apu_play_tone(BONUS_TONE_BYTE);
    }

    if (bonus_banner_timer > 0) --bonus_banner_timer;

    /* Collect Gold */
    for (i = 0; i < ACTIVE_GOLD_COUNT; ++i) {
        if (golds[i].active && check_aabb(player_x, player_y, golds[i].x, golds[i].y)) {
            score += SCORE_PER_GOLD;
            if (score > session_best) session_best = score;
            if ((score % 50) == 0 && difficulty < 12) {
                ++difficulty;
            }
#ifdef TARGET_NES60P
            apu_play_tone(0x5A);
#else
            apu_play_tone(0x9A);
#endif
            spawn_gold(i);
        }
    }

    /* Update Hornets */
    for (i = 0; i < ACTIVE_ENEMY_COUNT; ++i) {
        enemies[i].x += enemies[i].vx;
        enemies[i].y += enemies[i].vy;

        if (enemies[i].x <= 10 || enemies[i].x >= 238) enemies[i].vx = -enemies[i].vx;
        if (enemies[i].y <= 34 || enemies[i].y >= 204) enemies[i].vy = -enemies[i].vy;

        if (invuln_timer == 0 && check_aabb(player_x, player_y, enemies[i].x, enemies[i].y)) {
            apu_play_tone(0x1F);
            if (consume_life_or_stack()) {
                invuln_timer = 75;
            } else {
                state = STATE_GAMEOVER;
                render_hud_static();
                return;
            }
        }
    }
}

void main(void) {
    uint8_t joy = 0;
    uint8_t prev_joy = 0;
    uint8_t pressed = 0;

    is_pal_system = detect_tv_system();
    render_hud_static();

    while (1) {
        wait_vblank();
        oam_dma();

        if (state == STATE_PLAYING) {
            draw_number(8, 1, score);
            draw_2digit(20, 1, life_stack);
            draw_2digit(29, 1, lives);
            if (bonus_banner_timer > 0) {
                draw_text(10, 2, "+2 LIVES!");
            } else {
                draw_text(10, 2, "         ");
            }
            PPU_SCROLL = 0x00;
            PPU_SCROLL = 0x00;
        }

        ++frame_counter;
        rng_seed += frame_counter;

        prev_joy = joy;
        joy = read_joy1();
        pressed = joy & (uint8_t)(~prev_joy);

        if (state == STATE_TITLE) {
            if (pressed & BTN_B) {
                theme_idx = (theme_idx + 1) % 3;
                apply_palette();
            }
            if (pressed & BTN_START) {
                reset_session();
                state = STATE_PLAYING;
                render_hud_static();
            }
        } else if (state == STATE_PLAYING) {
            if (pressed & BTN_START) {
                state = STATE_PAUSED;
                render_hud_static();
            } else {
                update_gameplay(joy);
            }
        } else if (state == STATE_PAUSED) {
            if (pressed & BTN_B) {
                theme_idx = (theme_idx + 1) % 3;
                apply_palette();
            }
            if (pressed & BTN_START) {
                state = STATE_PLAYING;
                render_hud_static();
            }
        } else if (state == STATE_GAMEOVER) {
            if (pressed & BTN_START) {
                reset_session();
                state = STATE_PLAYING;
                render_hud_static();
            }
        }

        update_sprites();
    }
}
