/*
 * KAIJU RAMPAGE DS - Prototipe Gim Isometric 3D untuk Nintendo DS / DS Lite
 * Dibuat menggunakan libnds (devkitARM)
 *
 * Layar Atas  : Aksi kota isometric 3D (gedung, kaiju, ledakan, partikel)
 * Layar Bawah : Radar minimap, skor, combo, rage bar, tombol sentuh
 *
 * Kontrol:
 *   D-Pad      : Gerakkan Kaiju
 *   A / Layar  : Stomp (Hantam gedung di sekitar)
 *   B / Layar  : Atomic Breath (Semburan api jarak jauh saat Rage >= 30)
 *   START      : Mulai ulang / Lanjut ke Kota berikutnya
 */

#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define GRID_SIZE      10
#define MAX_PARTICLES  96

typedef enum {
    TILE_ROAD = 0,
    TILE_HOUSE = 1,
    TILE_OFFICE = 2,
    TILE_SKYSCRAPER = 3,
    TILE_TOWER = 4,
    TILE_RUBBLE = 5,
    TILE_PARK = 6
} TileType;

typedef struct {
    int type;
    int hp;
    int maxHp;
    int hitFlash;
    float height;
} Cell;

typedef struct {
    int active;
    float x, y, z;
    float vx, vy, vz;
    float size;
    int life;
    int color; // RGB15
} Particle;

typedef struct {
    float x, z;
    float facingX, facingZ;
    float walkPhase;
    int stompAnim;
    int breathTimer;
    int rage;       // 0..100
    int score;
    int combo;
    int comboTimer;
    int stage;
    int totalBuildings;
    int destroyedBuildings;
    int stageClear;
} GameState;

static Cell city[GRID_SIZE][GRID_SIZE];
static Particle particles[MAX_PARTICLES];
static GameState gs;

static float shakeTimer = 0.0f;
static unsigned int rngState = 1337u;

static unsigned int rng_next(void) {
    rngState = rngState * 1664525u + 1013904223u;
    return rngState;
}

static float rng_float(float lo, float hi) {
    float t = (float)(rng_next() & 0xFFFF) / 65535.0f;
    return lo + t * (hi - lo);
}

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/*---------------------------------------------------------------------------
 * Primitif 3D DS Hardware
 * Catatan penting libnds: glVertex3f memakai fixed-point v16 (rentang -8..7.99),
 * sehingga selalu gunakan kubus satuan [-0.5..0.5] + glTranslatef/glScalef!
 *---------------------------------------------------------------------------*/
static void draw_box(float sx, float sy, float sz,
                     int colTop, int colLeft, int colRight) {
    glPushMatrix();
    glScalef(sx, sy, sz);

    glBegin(GL_QUADS);
    // Atas (+Y)
    glColor(colTop);
    glVertex3f(-0.5f,  0.5f, -0.5f);
    glVertex3f( 0.5f,  0.5f, -0.5f);
    glVertex3f( 0.5f,  0.5f,  0.5f);
    glVertex3f(-0.5f,  0.5f,  0.5f);

    // Depan (+Z)
    glColor(colLeft);
    glVertex3f(-0.5f, -0.5f,  0.5f);
    glVertex3f( 0.5f, -0.5f,  0.5f);
    glVertex3f( 0.5f,  0.5f,  0.5f);
    glVertex3f(-0.5f,  0.5f,  0.5f);

    // Kanan (+X)
    glColor(colRight);
    glVertex3f( 0.5f, -0.5f,  0.5f);
    glVertex3f( 0.5f, -0.5f, -0.5f);
    glVertex3f( 0.5f,  0.5f, -0.5f);
    glVertex3f( 0.5f,  0.5f,  0.5f);

    // Belakang (-Z)
    glColor(colRight);
    glVertex3f( 0.5f, -0.5f, -0.5f);
    glVertex3f(-0.5f, -0.5f, -0.5f);
    glVertex3f(-0.5f,  0.5f, -0.5f);
    glVertex3f( 0.5f,  0.5f, -0.5f);

    // Kiri (-X)
    glColor(colLeft);
    glVertex3f(-0.5f, -0.5f, -0.5f);
    glVertex3f(-0.5f, -0.5f,  0.5f);
    glVertex3f(-0.5f,  0.5f,  0.5f);
    glVertex3f(-0.5f,  0.5f, -0.5f);
    glEnd();

    glPopMatrix();
}

static void spawn_particle(float x, float y, float z, int color, float speed, float size, int life) {
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (!particles[i].active) {
            particles[i].active = 1;
            particles[i].x = x;
            particles[i].y = y;
            particles[i].z = z;
            particles[i].vx = rng_float(-speed, speed);
            particles[i].vy = rng_float(speed * 0.6f, speed * 1.8f);
            particles[i].vz = rng_float(-speed, speed);
            particles[i].size = size;
            particles[i].life = life;
            particles[i].color = color;
            return;
        }
    }
}

static void spawn_explosion(float wx, float wy, float wz, int count, int fire) {
    for (int i = 0; i < count; i++) {
        int col = fire
            ? ((i % 2 == 0) ? RGB15(31, 18, 4) : RGB15(31, 6, 2))
            : ((i % 3 == 0) ? RGB15(26, 24, 20) : RGB15(16, 16, 18));
        spawn_particle(wx, wy, wz, col, 0.08f, rng_float(0.08f, 0.18f), 18 + (rng_next() % 20));
    }
}

static void build_city(int stage) {
    memset(particles, 0, sizeof(particles));
    gs.stage = stage;
    gs.totalBuildings = 0;
    gs.destroyedBuildings = 0;
    gs.stageClear = 0;
    gs.combo = 0;
    gs.comboTimer = 0;
    gs.stompAnim = 0;
    gs.breathTimer = 0;
    gs.x = 0.0f;
    gs.z = 0.0f;
    gs.facingX = 0.0f;
    gs.facingZ = 1.0f;
    gs.rage = 50;

    for (int z = 0; z < GRID_SIZE; z++) {
        for (int x = 0; x < GRID_SIZE; x++) {
            Cell *c = &city[z][x];
            c->hitFlash = 0;

            // Jalur jalan utama bersilangan di tengah
            if (x == 4 || x == 5 || z == 4 || z == 5) {
                c->type = TILE_ROAD;
                c->hp = 0;
                c->maxHp = 0;
                c->height = 0.05f;
                continue;
            }

            // Taman kecil di sudut tertentu
            if ((x == 1 && z == 1) || (x == 8 && z == 8)) {
                c->type = TILE_PARK;
                c->hp = 0;
                c->maxHp = 0;
                c->height = 0.06f;
                continue;
            }

            int r = (int)(rng_next() % 100);
            if (r < 14 + stage * 3) {
                c->type = TILE_SKYSCRAPER;
                c->maxHp = 3;
                c->height = 2.0f + rng_float(0.2f, 0.9f);
            } else if (r < 24 + stage * 2) {
                c->type = TILE_TOWER;
                c->maxHp = 2;
                c->height = 2.6f;
            } else if (r < 62) {
                c->type = TILE_OFFICE;
                c->maxHp = 2;
                c->height = 1.1f + rng_float(0.0f, 0.5f);
            } else {
                c->type = TILE_HOUSE;
                c->maxHp = 1;
                c->height = 0.55f + rng_float(0.0f, 0.25f);
            }
            c->hp = c->maxHp;
            gs.totalBuildings++;
        }
    }
}

static void world_to_grid(float wx, float wz, int *gx, int *gz) {
    *gx = (int)floorf(wx + GRID_SIZE * 0.5f);
    *gz = (int)floorf(wz + GRID_SIZE * 0.5f);
}

static void grid_to_world(int gx, int gz, float *wx, float *wz) {
    *wx = (float)gx - GRID_SIZE * 0.5f + 0.5f;
    *wz = (float)gz - GRID_SIZE * 0.5f + 0.5f;
}

static void damage_tile(int gx, int gz, int dmg, int isFire) {
    if (gx < 0 || gx >= GRID_SIZE || gz < 0 || gz >= GRID_SIZE) return;
    Cell *c = &city[gz][gx];
    if (c->hp <= 0) return;

    float wx, wz;
    grid_to_world(gx, gz, &wx, &wz);

    c->hp -= dmg;
    c->hitFlash = 8;
    spawn_explosion(wx, c->height * 0.6f, wz, isFire ? 10 : 7, isFire);
    shakeTimer = 10.0f;

    if (c->hp <= 0) {
        int pts = 100 * c->maxHp;
        c->type = TILE_RUBBLE;
        c->hp = 0;
        c->height = 0.16f;
        gs.destroyedBuildings++;
        gs.combo++;
        gs.comboTimer = 180; // 3 detik
        gs.score += pts * (gs.combo > 5 ? 5 : gs.combo);
        gs.rage += 12;
        if (gs.rage > 100) gs.rage = 100;
        spawn_explosion(wx, 0.4f, wz, 14, 1);

        if (gs.destroyedBuildings >= gs.totalBuildings) {
            gs.stageClear = 1;
        }
    }
}

static void do_stomp(void) {
    if (gs.stompAnim > 0) return;
    gs.stompAnim = 14;
    shakeTimer = 14.0f;

    int kgx, kgz;
    world_to_grid(gs.x, gs.z, &kgx, &kgz);
    for (int dz = -1; dz <= 1; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
            damage_tile(kgx + dx, kgz + dz, 1, 0);
        }
    }
    spawn_explosion(gs.x, 0.25f, gs.z, 12, 0);
}

static void do_breath(void) {
    if (gs.breathTimer > 0 || gs.rage < 30) return;
    gs.rage -= 30;
    gs.breathTimer = 26;
    shakeTimer = 18.0f;

    // Semburkan api sepanjang arah hadap Kaiju (maks 4 tile)
    for (int i = 1; i <= 4; i++) {
        float tx = gs.x + gs.facingX * (float)i * 0.9f;
        float tz = gs.z + gs.facingZ * (float)i * 0.9f;
        int gx, gz;
        world_to_grid(tx, tz, &gx, &gz);
        damage_tile(gx, gz, 2, 1);
        spawn_explosion(tx, 0.55f, tz, 6, 1);
    }
}

static void draw_city(void) {
    // Pelat dasar kota
    glPushMatrix();
    glTranslatef(0.0f, -0.05f, 0.0f);
    draw_box(GRID_SIZE + 0.4f, 0.1f, GRID_SIZE + 0.4f,
             RGB15(8, 10, 12), RGB15(5, 6, 8), RGB15(4, 5, 7));
    glPopMatrix();

    for (int z = 0; z < GRID_SIZE; z++) {
        for (int x = 0; x < GRID_SIZE; x++) {
            Cell *c = &city[z][x];
            float wx, wz;
            grid_to_world(x, z, &wx, &wz);

            if (c->type == TILE_ROAD) {
                glPushMatrix();
                glTranslatef(wx, 0.01f, wz);
                draw_box(0.96f, 0.02f, 0.96f,
                         RGB15(7, 7, 9), RGB15(5, 5, 7), RGB15(4, 4, 6));
                // Garis marka jalan
                if ((x + z) % 2 == 0) {
                    glTranslatef(0.0f, 0.02f, 0.0f);
                    draw_box(0.18f, 0.01f, 0.18f,
                             RGB15(28, 25, 10), RGB15(22, 20, 8), RGB15(18, 16, 6));
                }
                glPopMatrix();
                continue;
            }

            if (c->type == TILE_PARK) {
                glPushMatrix();
                glTranslatef(wx, 0.02f, wz);
                draw_box(0.94f, 0.04f, 0.94f,
                         RGB15(6, 20, 8), RGB15(4, 14, 6), RGB15(3, 10, 4));
                glTranslatef(0.0f, 0.22f, 0.0f);
                draw_box(0.32f, 0.36f, 0.32f,
                         RGB15(8, 26, 9), RGB15(5, 18, 6), RGB15(4, 12, 4));
                glPopMatrix();
                continue;
            }

            if (c->type == TILE_RUBBLE) {
                glPushMatrix();
                glTranslatef(wx, 0.08f, wz);
                draw_box(0.84f, 0.16f, 0.84f,
                         RGB15(11, 10, 10), RGB15(8, 7, 7), RGB15(6, 5, 5));
                glTranslatef(0.18f, 0.12f, -0.15f);
                draw_box(0.30f, 0.16f, 0.28f,
                         RGB15(14, 13, 12), RGB15(9, 8, 8), RGB15(7, 6, 6));
                glPopMatrix();
                continue;
            }

            // Gedung berdiri
            int cTop, cLeft, cRight;
            if (c->hitFlash > 0) {
                cTop   = RGB15(31, 24, 10);
                cLeft  = RGB15(31, 14, 6);
                cRight = RGB15(28, 10, 4);
            } else if (c->type == TILE_SKYSCRAPER) {
                cTop   = RGB15(18, 24, 30);
                cLeft  = RGB15(10, 16, 24);
                cRight = RGB15(6, 10, 18);
            } else if (c->type == TILE_TOWER) {
                cTop   = RGB15(28, 10, 10);
                cLeft  = RGB15(22, 7, 7);
                cRight = RGB15(14, 4, 4);
            } else if (c->type == TILE_OFFICE) {
                cTop   = RGB15(22, 22, 20);
                cLeft  = RGB15(16, 15, 14);
                cRight = RGB15(11, 10, 10);
            } else {
                cTop   = RGB15(24, 14, 10);
                cLeft  = RGB15(20, 18, 15);
                cRight = RGB15(14, 12, 10);
            }

            float w = (c->type == TILE_HOUSE) ? 0.68f : 0.80f;
            float h = c->height * ((float)c->hp / (float)c->maxHp);
            if (h < 0.35f) h = 0.35f;

            glPushMatrix();
            glTranslatef(wx, h * 0.5f, wz);
            draw_box(w, h, w, cTop, cLeft, cRight);
            // Antena menara
            if (c->type == TILE_TOWER) {
                glTranslatef(0.0f, h * 0.5f + 0.22f, 0.0f);
                draw_box(0.12f, 0.44f, 0.12f,
                         RGB15(31, 31, 20), RGB15(24, 24, 16), RGB15(18, 18, 12));
            }
            glPopMatrix();
        }
    }
}

static void draw_kaiju(void) {
    float hop = fabsf(sinf(gs.walkPhase)) * 0.08f;
    if (gs.stompAnim > 0) {
        hop = (gs.stompAnim > 7) ? 0.35f : 0.02f;
    }

    int spineColor = (gs.rage >= 30) ? RGB15(6, 28, 31) : RGB15(20, 26, 12);

    glPushMatrix();
    glTranslatef(gs.x, hop, gs.z);

    // Arah hadap Kaiju
    float angleDeg = atan2f(gs.facingX, gs.facingZ) * 57.2957795f;
    glRotatef(angleDeg, 0.0f, 1.0f, 0.0f);

    // Badan utama
    glPushMatrix();
    glTranslatef(0.0f, 0.55f, 0.0f);
    draw_box(0.56f, 0.68f, 0.44f,
             RGB15(6, 20, 10), RGB15(4, 14, 7), RGB15(2, 10, 5));
    glPopMatrix();

    // Kepala & moncong
    glPushMatrix();
    glTranslatef(0.0f, 1.02f, 0.14f);
    draw_box(0.42f, 0.32f, 0.48f,
             RGB15(8, 22, 11), RGB15(5, 16, 8), RGB15(3, 11, 5));
    // Mata kuning
    glTranslatef(-0.14f, 0.06f, 0.24f);
    draw_box(0.09f, 0.08f, 0.06f,
             RGB15(31, 28, 4), RGB15(31, 22, 0), RGB15(28, 18, 0));
    glTranslatef(0.28f, 0.0f, 0.0f);
    draw_box(0.09f, 0.08f, 0.06f,
             RGB15(31, 28, 4), RGB15(31, 22, 0), RGB15(28, 18, 0));
    glPopMatrix();

    // Sirip punggung (glowing cyan saat Rage siap untuk Atomic Breath!)
    glPushMatrix();
    glTranslatef(0.0f, 0.68f, -0.26f);
    draw_box(0.14f, 0.26f, 0.16f, spineColor, spineColor, spineColor);
    glTranslatef(0.0f, -0.26f, -0.06f);
    draw_box(0.12f, 0.22f, 0.16f, spineColor, spineColor, spineColor);
    glPopMatrix();

    // Ekor
    glPushMatrix();
    glTranslatef(0.0f, 0.26f, -0.45f);
    draw_box(0.24f, 0.24f, 0.48f,
             RGB15(5, 18, 9), RGB15(3, 12, 6), RGB15(2, 9, 4));
    glPopMatrix();

    // Kaki kiri & kanan
    float legSwing = sinf(gs.walkPhase) * 0.12f;
    glPushMatrix();
    glTranslatef(-0.18f, 0.18f, legSwing);
    draw_box(0.20f, 0.34f, 0.24f,
             RGB15(4, 15, 7), RGB15(3, 11, 5), RGB15(2, 8, 4));
    glPopMatrix();

    glPushMatrix();
    glTranslatef(0.18f, 0.18f, -legSwing);
    draw_box(0.20f, 0.34f, 0.24f,
             RGB15(4, 15, 7), RGB15(3, 11, 5), RGB15(2, 8, 4));
    glPopMatrix();

    // Sinar Atomic Breath saat aktif
    if (gs.breathTimer > 0) {
        glPushMatrix();
        glTranslatef(0.0f, 0.92f, 1.45f);
        draw_box(0.22f, 0.22f, 2.2f,
                 RGB15(10, 31, 31), RGB15(4, 24, 31), RGB15(2, 16, 28));
        glPopMatrix();
    }

    glPopMatrix();
}

static void draw_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (!particles[i].active) continue;
        Particle *p = &particles[i];
        glPushMatrix();
        glTranslatef(p->x, p->y, p->z);
        draw_box(p->size, p->size, p->size, p->color, p->color, p->color);
        glPopMatrix();
    }
}

static void update_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (!particles[i].active) continue;
        Particle *p = &particles[i];
        p->x += p->vx;
        p->y += p->vy;
        p->z += p->vz;
        p->vy -= 0.008f; // gravitasi
        if (p->y < 0.05f) {
            p->y = 0.05f;
            p->vy = -p->vy * 0.3f;
        }
        p->life--;
        if (p->life <= 0) {
            p->active = 0;
        }
    }
}

static void render_sub_ui(void) {
    consoleClear();
    printf("\x1b[36m=== KAIJU RAMPAGE DS ===\x1b[37m\n");
    printf("KOTA %d   SKOR: %d\n", gs.stage, gs.score);
    int pct = (gs.totalBuildings > 0) ? (gs.destroyedBuildings * 100 / gs.totalBuildings) : 100;
    printf("HANCUR: %d%%  COMBO: x%d\n", pct, (gs.combo > 0 ? gs.combo : 1));

    // Rage bar
    printf("RAGE : [");
    int bars = gs.rage / 10;
    for (int i = 0; i < 10; i++) {
        if (i < bars) {
            printf(gs.rage >= 30 ? "\x1b[36m#" : "\x1b[33m#");
        } else {
            printf("\x1b[30m-");
        }
    }
    printf("\x1b[37m] %d%%\n", gs.rage);

    // Minimap 10x10
    int kgx, kgz;
    world_to_grid(gs.x, gs.z, &kgx, &kgz);
    printf("\n   --- RADAR KOTA ---\n");
    for (int z = 0; z < GRID_SIZE; z++) {
        printf("      ");
        for (int x = 0; x < GRID_SIZE; x++) {
            if (x == kgx && z == kgz) {
                printf("\x1b[32mK");
            } else {
                switch (city[z][x].type) {
                    case TILE_SKYSCRAPER: printf("\x1b[36m#"); break;
                    case TILE_TOWER:      printf("\x1b[31m!"); break;
                    case TILE_OFFICE:     printf("\x1b[37m="); break;
                    case TILE_HOUSE:      printf("\x1b[33m+"); break;
                    case TILE_PARK:       printf("\x1b[32m*"); break;
                    case TILE_RUBBLE:     printf("\x1b[30m."); break;
                    default:              printf("\x1b[30m "); break;
                }
            }
        }
        printf("\x1b[37m\n");
    }

    if (gs.stageClear) {
        printf("\n\x1b[32m  KOTA RATA DENGAN TANAH!\x1b[37m\n");
        printf("  Tekan START -> Kota %d\n", gs.stage + 1);
    } else {
        printf("\n\x1b[33m[A / Kiri Layar] STOMP\x1b[37m\n");
        printf("\x1b[36m[B / Kanan Layar] BREATH (30%%)\x1b[37m\n");
        printf("[D-Pad] Jalan   [START] Ulang\n");
    }
}

int main(void) {
    // Layar atas = 3D hardware, layar bawah = konsol UI 2D
    videoSetMode(MODE_0_3D);
    consoleDemoInit();

    glInit();
    glEnable(GL_ANTIALIAS);
    glClearColor(5, 10, 20, 31);
    glClearPolyID(63);
    glClearDepth(0x7FFF);
    glViewport(0, 0, 255, 191);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(-6.0f, 6.0f, -4.5f, 4.5f, 0.1f, 80.0f);

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);

    build_city(1);

    int frame = 0;
    while (pmMainLoop()) {
        scanKeys();
        u32 held = keysHeld();
        u32 down = keysDown();

        if (down & KEY_START) {
            if (gs.stageClear) {
                build_city(gs.stage + 1);
            } else {
                gs.score = 0;
                build_city(1);
            }
        }

        // Pergerakan D-Pad disesuaikan sudut pandang isometric (diputar 45 derajat)
        float dx = 0.0f, dz = 0.0f;
        if (held & KEY_UP)    { dx -= 1.0f; dz -= 1.0f; }
        if (held & KEY_DOWN)  { dx += 1.0f; dz += 1.0f; }
        if (held & KEY_LEFT)  { dx -= 1.0f; dz += 1.0f; }
        if (held & KEY_RIGHT) { dx += 1.0f; dz -= 1.0f; }

        if (dx != 0.0f || dz != 0.0f) {
            float len = sqrtf(dx * dx + dz * dz);
            dx /= len;
            dz /= len;
            float speed = 0.07f;
            gs.x = clampf(gs.x + dx * speed, -4.6f, 4.6f);
            gs.z = clampf(gs.z + dz * speed, -4.6f, 4.6f);
            gs.facingX = dx;
            gs.facingZ = dz;
            gs.walkPhase += 0.25f;
        }

        // Kontrol aksi tombol + layar sentuh
        if (down & KEY_A) do_stomp();
        if (down & KEY_B) do_breath();

        if (down & KEY_TOUCH) {
            touchPosition touch;
            touchRead(&touch);
            if (touch.px < 128) {
                do_stomp();
            } else {
                do_breath();
            }
        }

        // Timer animasi & efek
        if (gs.stompAnim > 0) gs.stompAnim--;
        if (gs.breathTimer > 0) gs.breathTimer--;
        if (gs.comboTimer > 0) {
            gs.comboTimer--;
            if (gs.comboTimer == 0) gs.combo = 0;
        }
        if (shakeTimer > 0.0f) shakeTimer -= 1.0f;

        for (int z = 0; z < GRID_SIZE; z++) {
            for (int x = 0; x < GRID_SIZE; x++) {
                if (city[z][x].hitFlash > 0) city[z][x].hitFlash--;
            }
        }

        update_particles();

        // Render 3D isometric
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        float sx = (shakeTimer > 0.0f) ? rng_float(-0.18f, 0.18f) : 0.0f;
        float sy = (shakeTimer > 0.0f) ? rng_float(-0.14f, 0.14f) : 0.0f;

        gluLookAt(10.0f + sx, 10.0f + sy, 10.0f,
                  0.0f, 0.2f, 0.0f,
                  0.0f, 1.0f, 0.0f);

        draw_city();
        draw_kaiju();
        draw_particles();

        glFlush(0);
        swiWaitForVBlank();

        // Update UI layar bawah setiap 4 frame biar ringan
        if ((frame & 3) == 0) {
            render_sub_ui();
        }
        frame++;
    }

    return 0;
}
