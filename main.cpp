// ============================================================================
//  3D MINI GOLF - WINDMILL CHALLENGE   (C++ / OpenGL fixed pipeline / FreeGLUT)
//  One level, 3 shots per attempt. Avoid the rotating windmill blades!
//
//  Where each Computer Graphics concept is implemented:
//   - 3D modeling (primitives) : drawGolfCourse, drawHole, drawGolfBall, drawTree
//   - Transformations          : glTranslatef / glRotatef / glScalef everywhere
//   - Hierarchical modeling    : drawWindmill (tower -> shaft -> hub -> blades)
//   - Camera + projections     : display() -> gluPerspective, gluLookAt, glOrtho (HUD)
//   - Lighting + materials     : init() (LIGHT0 + spotlight LIGHT1), setMaterial()
//   - Texture mapping          : createGrassTexture, drawGolfCourse
//   - Interaction              : handleKeyboard, handleSpecialKeys, mouseClick
//   - Animation                : timerFunc -> updateGameState
// ============================================================================
#define _CRT_SECURE_NO_WARNINGS
#include <GL/freeglut.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#ifdef _MSC_VER
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "glu32.lib")
#endif

// ----------------------------- constants -----------------------------------
const float PI = 3.14159265f;
const float HALF_W = 4.0f, HALF_L = 10.0f;      // course: x in [-4,4], z in [-10,10]
const float TEE_Z = 8.0f, HOLE_Z = -8.0f;       // tee and hole are on the line x = 0
const float BALL_R = 0.2f, HOLE_R = 0.42f;
const int   MAX_SHOTS = 3;                      // shots allowed per attempt

const float MAX_SPEED = 20.0f;                  // launch speed at 100% power
const float FRICTION_CONST = 0.8f, FRICTION_LIN = 0.5f;
const float STOP_SPEED = 0.2f, WALL_BOUNCE = 0.75f;

const float TOWER_R = 0.55f, TOWER_H = 2.75f;   // windmill at the centre of the course
const float HUB_Y = 3.0f, HUB_Z = 2.2f;         // hub height, hub offset towards the tee
const float BLADE_LEN = 2.8f, BLADE_W = 0.2f, BLADE_T = 0.1f;   // W/T are half-sizes
const float WIND_SPEED = 150.0f;                 // degrees per second

// ----------------------------- game state ----------------------------------
enum GameState { MENU, PLAYING, VICTORY, GAME_OVER };
GameState state = MENU;
bool  topView = false;                          // false = follow camera, true = top-down
int   winW = 1280, winH = 720, shots = 0, lastTime = 0;
float ballX, ballZ, vx, vz;                     // ball position and velocity (X and Z)
bool  moving = false;
float aim = 0.0f, power = 0.5f;                 // aim angle (0 = towards the hole), power 0.05..1
float windAngle = 0.0f, timeSec = 0.0f;         // shared blade angle, animation clock
const char* overReason = "";
GLuint grassTex;
GLUquadric* q;

// ----------------------------- helpers -------------------------------------
static void setMaterial(float r, float g, float b, float spec, float shin)
{
    GLfloat amb[] = { r * 0.45f, g * 0.45f, b * 0.45f, 1 }, dif[] = { r, g, b, 1 }, spc[] = { spec, spec, spec, 1 };
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, amb);
    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, spc);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, shin);
}

// Box = unit cube with translation + scaling
static void box(float cx, float cy, float cz, float sx, float sy, float sz)
{
    glPushMatrix();
    glTranslatef(cx, cy, cz);
    glScalef(sx, sy, sz);
    glutSolidCube(1.0);
    glPopMatrix();
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Procedural grass: noise + mowing stripes
static void createGrassTexture()
{
    const int N = 64;
    static unsigned char img[N * N * 3];
    srand(7);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float shade = ((y / 8) % 2 ? 1.0f : 0.88f) * (0.75f + (rand() % 50) / 100.0f);
            int i = (y * N + x) * 3;
            img[i] = (unsigned char)(50 * shade);
            img[i + 1] = (unsigned char)(150 * shade);
            img[i + 2] = (unsigned char)(40 * shade);
        }
    glGenTextures(1, &grassTex);
    glBindTexture(GL_TEXTURE_2D, grassTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, N, N, 0, GL_RGB, GL_UNSIGNED_BYTE, img);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

// ----------------------------- game flow -----------------------------------
static bool canShoot() { return state == PLAYING && !moving && shots < MAX_SHOTS; }

void restartGame()            // resets ball, velocity, shots, power, windmill
{
    shots = 0;
    ballX = 0; ballZ = TEE_Z;
    vx = vz = 0; moving = false;
    aim = 0; power = 0.5f; windAngle = 0;
    state = PLAYING;
}

static void gameOver(const char* reason)
{
    moving = false; vx = vz = 0;
    overReason = reason;
    state = GAME_OVER;
}

void changeCamera() { topView = !topView; }

// A shot is counted ONLY here, when the ball is really launched
static void launchBall()
{
    if (!canShoot()) return;
    shots++;
    vx = sinf(aim) * power * MAX_SPEED;
    vz = -cosf(aim) * power * MAX_SPEED;
    moving = true;
}

// ----------------------------- physics -------------------------------------
void updateWindmill(float dt)
{
    windAngle += WIND_SPEED * dt;
    if (windAngle >= 360.0f) windAngle -= 360.0f;
}

// Walls, tower, windmill blades and hole
void checkCollisions(float dt)
{
    if (state != PLAYING) return;

    // walls: reflect the velocity component
    float lx = HALF_W - BALL_R, lz = HALF_L - BALL_R;
    if (ballX > lx) { ballX = lx; vx = -vx * WALL_BOUNCE; }
    if (ballX < -lx) { ballX = -lx; vx = -vx * WALL_BOUNCE; }
    if (ballZ > lz) { ballZ = lz; vz = -vz * WALL_BOUNCE; }
    if (ballZ < -lz) { ballZ = -lz; vz = -vz * WALL_BOUNCE; }

    // windmill tower: solid circle, the ball bounces off
    float d = sqrtf(ballX * ballX + ballZ * ballZ), minD = TOWER_R + BALL_R;
    if (d < minD && d > 0.0001f) {
        float nx = ballX / d, nz = ballZ / d, vn = vx * nx + vz * nz;
        ballX = nx * minD; ballZ = nz * minD;
        if (vn < 0) { vx -= (1 + WALL_BOUNCE) * vn * nx; vz -= (1 + WALL_BOUNCE) * vn * nz; }
    }

    // blades: distance from ball to each blade segment (in the blade plane)
    if (fabsf(ballZ - HUB_Z) < BLADE_T + BALL_R) {
        float px = ballX, py = BALL_R - HUB_Y;                  // ball relative to hub
        for (int i = 0; i < 4; i++) {
            float a = (windAngle + 90.0f * i) * PI / 180.0f;
            float bx = -sinf(a), by = cosf(a);                  // blade direction
            float t = clampf(px * bx + py * by, 0.0f, BLADE_LEN);
            float cx = px - t * bx, cy = py - t * by;           // vector from closest blade point
            if (sqrtf(cx * cx + cy * cy) < BLADE_W + BALL_R * 0.8f) {
                gameOver("A windmill blade hit your ball!");
                return;
            }
        }
    }

    // hole: slow enough and over the opening -> the ball drops in
    float hx = -ballX, hz = HOLE_Z - ballZ;
    float hd = sqrtf(hx * hx + hz * hz), sp = sqrtf(vx * vx + vz * vz);
    if (hd < HOLE_R * 0.9f && sp < 8.0f) { moving = false; vx = vz = 0; state = VICTORY; return; }
    if (hd < HOLE_R * 1.8f && sp < 3.5f && hd > 0.001f) {       // gentle pull into the hole
        vx += hx / hd * 5.0f * dt;
        vz += hz / hd * 5.0f * dt;
    }
}

void updateBallPhysics(float dt)
{
    if (!moving) return;
    const int SUB = 4;                           // sub-steps avoid tunnelling through blades
    float h = dt / SUB;
    for (int i = 0; i < SUB; i++) {
        ballX += vx * h;                         // velocity -> position
        ballZ += vz * h;
        float sp = sqrtf(vx * vx + vz * vz);
        if (sp > 0) {                            // friction
            float ns = sp - (FRICTION_CONST + FRICTION_LIN * sp) * h;
            if (ns < 0) ns = 0;
            vx *= ns / sp; vz *= ns / sp;
        }
        checkCollisions(h);
        if (state != PLAYING) return;
        if (sqrtf(vx * vx + vz * vz) < STOP_SPEED) {            // ball stopped
            vx = vz = 0; moving = false;
            if (shots >= MAX_SHOTS) gameOver("You used all 3 shots!");
            return;
        }
    }
}

// Main update, called every timer tick
void updateGameState(float dt)
{
    timeSec += dt;
    updateWindmill(dt);
    if (state == PLAYING) {
        updateBallPhysics(dt);
        if (!moving) checkCollisions(0.0f);      // blade sweeping onto a resting ball
    }
}

// ----------------------------- 3D drawing ----------------------------------
void drawGolfCourse()
{
    const float W = HALF_W, L = HALF_L;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, grassTex);

    setMaterial(0.45f, 0.75f, 0.5f, 0.0f, 1.0f);            // outer lawn
    glNormal3f(0, 1, 0);
    glBegin(GL_QUADS);
    glTexCoord2f(-15, -15); glVertex3f(-60, -0.7f, -60);
    glTexCoord2f(-15, 15); glVertex3f(-60, -0.7f, 60);
    glTexCoord2f(15, 15); glVertex3f(60, -0.7f, 60);
    glTexCoord2f(15, -15); glVertex3f(60, -0.7f, -60);
    glEnd();

    setMaterial(1.0f, 1.0f, 1.0f, 0.05f, 8.0f);             // playing surface (1x1 quads: smooth spotlight)
    glBegin(GL_QUADS);
    for (int z = -(int)L; z < (int)L; z++)
        for (int x = -(int)W; x < (int)W; x++) {
            glNormal3f(0, 1, 0);
            glTexCoord2f(x * 0.5f, z * 0.5f);             glVertex3f((float)x, 0, (float)z);
            glTexCoord2f(x * 0.5f, (z + 1) * 0.5f);       glVertex3f((float)x, 0, (float)z + 1);
            glTexCoord2f((x + 1) * 0.5f, (z + 1) * 0.5f); glVertex3f((float)x + 1, 0, (float)z + 1);
            glTexCoord2f((x + 1) * 0.5f, z * 0.5f);       glVertex3f((float)x + 1, 0, (float)z);
        }
    glEnd();
    glDisable(GL_TEXTURE_2D);

    setMaterial(0.10f, 0.35f, 0.80f, 0.4f, 30.0f);          // blue decorative frame
    box(0, -0.32f, 0, 2 * (W + 1.3f), 0.6f, 2 * (L + 1.3f));

    setMaterial(1.0f, 0.55f, 0.1f, 0.5f, 40.0f);            // orange borders
    box(-(W + 0.2f), 0.25f, 0, 0.4f, 0.5f, 2 * L + 0.8f);
    box((W + 0.2f), 0.25f, 0, 0.4f, 0.5f, 2 * L + 0.8f);
    box(0, 0.25f, -(L + 0.2f), 2 * W, 0.5f, 0.4f);
    box(0, 0.25f, (L + 0.2f), 2 * W, 0.5f, 0.4f);

    setMaterial(1.0f, 1.0f, 1.0f, 0.8f, 80.0f);             // white corner balls
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sz = -1; sz <= 1; sz += 2) {
            glPushMatrix();
            glTranslatef(sx * (W + 0.2f), 0.6f, sz * (L + 0.2f));
            glutSolidSphere(0.3, 16, 16);
            glPopMatrix();
        }
}

void drawHole()
{
    glPushMatrix();                                  // dark opening + metal rim
    glTranslatef(0, 0.013f, HOLE_Z);
    glRotatef(-90, 1, 0, 0);                         // lay disks flat on the grass
    setMaterial(0.02f, 0.02f, 0.03f, 0.0f, 1.0f);
    gluDisk(q, 0.0, HOLE_R, 32, 1);
    glTranslatef(0, 0, 0.01f);
    setMaterial(0.9f, 0.92f, 0.98f, 0.9f, 70.0f);
    glutSolidTorus(0.035, HOLE_R + 0.02, 10, 32);
    glPopMatrix();

    glPushMatrix();                                  // tee marker
    glTranslatef(0, 0.012f, TEE_Z);
    glRotatef(-90, 1, 0, 0);
    setMaterial(1.0f, 1.0f, 1.0f, 0.2f, 10.0f);
    gluDisk(q, 0.0, 0.5, 32, 1);
    glPopMatrix();
}

// Waving flag (pole = cylinder, cloth = quad strip), uses scaling
static void drawFlag(float x, float z, float scale, float r, float g, float b)
{
    glPushMatrix();
    glTranslatef(x, 0, z);
    glScalef(scale, scale, scale);
    setMaterial(0.95f, 0.95f, 0.95f, 0.6f, 40.0f);
    glPushMatrix();
    glRotatef(-90, 1, 0, 0);
    gluCylinder(q, 0.04, 0.04, 2.2, 10, 1);
    glPopMatrix();
    setMaterial(r, g, b, 0.2f, 10.0f);
    glNormal3f(0, 0, 1);
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= 8; i++) {
        float u = i / 8.0f, wave = sinf(u * 6.0f - timeSec * 6.0f) * 0.08f * u;
        glVertex3f(u * 0.9f, 2.1f - u * 0.2f, wave);
        glVertex3f(u * 0.9f, 1.6f + u * 0.2f, wave);
    }
    glEnd();
    glPopMatrix();
}

static void drawTree(float x, float z, float scale)
{
    glPushMatrix();
    glTranslatef(x, -0.7f, z);
    glScalef(scale, scale, scale);
    glRotatef(sinf(timeSec * 0.8f + x) * 1.5f, 0, 0, 1);    // gentle sway
    glRotatef(-90, 1, 0, 0);                                 // cylinder/cones point up
    setMaterial(0.45f, 0.28f, 0.12f, 0.1f, 5.0f);
    gluCylinder(q, 0.22, 0.16, 1.4, 12, 1);
    setMaterial(0.1f, 0.5f, 0.2f, 0.15f, 10.0f);
    glTranslatef(0, 0, 1.0f);
    glutSolidCone(1.2, 1.4, 16, 2);
    glTranslatef(0, 0, 0.9f);
    glutSolidCone(0.9, 1.3, 16, 2);
    glPopMatrix();
}

// Hierarchical windmill: root -> tower -> shaft -> hub -> 4 blades
void drawWindmill()
{
    glPushMatrix();                                          // root
    setMaterial(0.15f, 0.42f, 0.9f, 0.4f, 30.0f);            // central support (tower)
    glPushMatrix();
    glRotatef(-90, 1, 0, 0);
    gluCylinder(q, TOWER_R, 0.38, TOWER_H, 24, 4);
    glPopMatrix();
    setMaterial(1.0f, 0.55f, 0.1f, 0.5f, 40.0f);             // roof
    glPushMatrix();
    glTranslatef(0, TOWER_H, 0);
    glRotatef(-90, 1, 0, 0);
    glutSolidCone(0.7, 0.6, 20, 2);
    glPopMatrix();

    glPushMatrix();                                          // child 1: top of tower
    glTranslatef(0, HUB_Y, 0);
    setMaterial(0.6f, 0.6f, 0.65f, 0.8f, 60.0f);
    gluCylinder(q, 0.12, 0.12, HUB_Z, 12, 1);                // shaft along +Z

    glPushMatrix();                                          // child 2: rotating hub
    glTranslatef(0, 0, HUB_Z);
    setMaterial(1.0f, 1.0f, 1.0f, 0.8f, 80.0f);
    glutSolidSphere(0.3, 20, 20);
    glRotatef(windAngle, 0, 0, 1);                           // ONE shared angle for all blades
    for (int i = 0; i < 4; i++) {                            // child 3: blades relative to the hub
        glPushMatrix();
        glRotatef(90.0f * i, 0, 0, 1);
        setMaterial(1.0f, 0.55f, 0.1f, 0.4f, 30.0f);
        box(0, BLADE_LEN / 2, 0, 2 * BLADE_W, BLADE_LEN, 2 * BLADE_T);
        glPopMatrix();
    }
    glPopMatrix();
    glPopMatrix();
    glPopMatrix();
}

void drawGolfBall()
{
    if (state == VICTORY) return;                            // ball dropped into the hole
    glPushMatrix();
    glTranslatef(ballX, BALL_R, ballZ);
    setMaterial(1.0f, 1.0f, 1.0f, 1.0f, 90.0f);
    glutSolidSphere(BALL_R, 32, 32);
    glPopMatrix();
}

// Arrow on the grass: direction = aim, length = power
static void drawAimArrow()
{
    if (!canShoot()) return;
    float dx = sinf(aim), dz = -cosf(aim), px = -dz, pz = dx;
    float x0 = ballX + dx * 0.35f, z0 = ballZ + dz * 0.35f;
    float len = 1.0f + power * 4.0f, x1 = x0 + dx * len, z1 = z0 + dz * len, y = 0.03f;
    glDisable(GL_LIGHTING);
    glColor3f(0.3f + power * 0.7f, 0.9f - power * 0.4f, 0.15f);
    glBegin(GL_QUADS);
    glVertex3f(x0 + px * 0.07f, y, z0 + pz * 0.07f);
    glVertex3f(x0 - px * 0.07f, y, z0 - pz * 0.07f);
    glVertex3f(x1 - px * 0.07f, y, z1 - pz * 0.07f);
    glVertex3f(x1 + px * 0.07f, y, z1 + pz * 0.07f);
    glEnd();
    glColor3f(1.0f, 0.55f, 0.1f);
    glBegin(GL_TRIANGLES);
    glVertex3f(x1 + px * 0.2f, y, z1 + pz * 0.2f);
    glVertex3f(x1 - px * 0.2f, y, z1 - pz * 0.2f);
    glVertex3f(x1 + dx * 0.45f, y, z1 + dz * 0.45f);
    glEnd();
    glEnable(GL_LIGHTING);
}

// ----------------------------- HUD (2D, orthographic) -----------------------
static void text(float x, float y, const char* s, void* f = GLUT_BITMAP_HELVETICA_18)
{
    glRasterPos2f(x, y);
    for (; *s; ++s) glutBitmapCharacter(f, *s);
}

static void textC(float cx, float y, const char* s, void* f = GLUT_BITMAP_HELVETICA_18)
{
    text(cx - glutBitmapLength(f, (const unsigned char*)s) / 2.0f, y, s, f);
}

static void rect(float x, float y, float w, float h, float r, float g, float b, float a)
{
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + w, y); glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
}

static void panel(float x, float y, float w, float h)
{
    rect(x, y, w, h, 0.08f, 0.2f, 0.5f, 0.85f);
    glLineWidth(2.0f);
    glColor3f(1.0f, 0.55f, 0.1f);
    glBegin(GL_LINE_LOOP);
    glVertex2f(x, y); glVertex2f(x + w, y); glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
}

// Big centred message with a button (menu / victory / game over)
static void drawMessage(const char* title, const char* l1, const char* l2, const char* btn)
{
    float cx = winW / 2.0f, cy = winH / 2.0f;
    rect(0, 0, (float)winW, (float)winH, 0.0f, 0.05f, 0.15f, 0.55f);
    panel(cx - 290, cy - 170, 580, 340);
    glColor3f(1.0f, 0.6f, 0.15f);  textC(cx, cy + 110, title, GLUT_BITMAP_TIMES_ROMAN_24);
    glColor3f(1, 1, 1);            textC(cx, cy + 60, l1);  textC(cx, cy + 25, l2);
    rect(cx - 110, cy - 130, 220, 54, 1.0f, 0.55f, 0.1f, 1.0f);       // button
    glColor3f(1, 1, 1);            textC(cx, cy - 110, btn, GLUT_BITMAP_TIMES_ROMAN_24);
}

void drawHUD()
{
    char buf[96];
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, winW, 0, winH, -1, 1);                         // 2D projection in pixels
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_LIGHTING); glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // info panel: level, shots used / max / remaining, power
    panel(20, winH - 170, 270, 150);
    glColor3f(1.0f, 0.65f, 0.2f); text(36, winH - 48, "LEVEL: WINDMILL CHALLENGE", GLUT_BITMAP_HELVETICA_12);
    glColor3f(1, 1, 1);
    snprintf(buf, sizeof(buf), "Shots Used: %d", shots);                 text(36, winH - 80, buf);
    snprintf(buf, sizeof(buf), "Max Shots: %d", MAX_SHOTS);              text(36, winH - 105, buf);
    snprintf(buf, sizeof(buf), "Remaining: %d", MAX_SHOTS - shots);      text(36, winH - 130, buf);
    snprintf(buf, sizeof(buf), "Power: %d%%", (int)(power * 100 + 0.5f)); text(36, winH - 155, buf);

    // camera panel
    panel(winW - 260, winH - 66, 240, 46);
    glColor3f(1, 1, 1);
    snprintf(buf, sizeof(buf), "CAMERA: %s  [C]", topView ? "TOP-DOWN" : "FOLLOW");
    textC(winW - 140.0f, winH - 50.0f, buf);

    // power bar with colour gradient (green -> orange)
    float bw = 400, bh = 26, bx = (winW - bw) / 2, by = 30;
    panel(bx - 12, by - 12, bw + 24, bh + 50);
    rect(bx, by, bw, bh, 0, 0, 0, 0.5f);
    glBegin(GL_QUADS);
    glColor3f(0.2f, 0.8f, 0.3f);                   glVertex2f(bx, by); glVertex2f(bx, by + bh);
    glColor3f(1.0f, 0.75f - 0.5f * power, 0.1f);   glVertex2f(bx + bw * power, by + bh); glVertex2f(bx + bw * power, by);
    glEnd();
    glColor3f(1, 1, 1);
    text(bx, by + bh + 8, "SHOOTING POWER");
    if (moving) textC(winW / 2.0f, by + bh + 60, "Ball is moving...");

    // controls panel
    panel(winW - 260, 20, 240, 150);
    glColor3f(1.0f, 0.65f, 0.2f); text(winW - 244, 145, "CONTROLS", GLUT_BITMAP_HELVETICA_12);
    glColor3f(1, 1, 1);
    const char* keys[] = { "LEFT / RIGHT : Aim", "UP / DOWN : Power", "SPACE : Shoot", "C : Camera", "R : Restart", "ESC : Exit" };
    for (int i = 0; i < 6; i++) text(winW - 244, 122 - i * 18.0f, keys[i], GLUT_BITMAP_HELVETICA_12);

    // state screens
    if (state == MENU)
        drawMessage("3D MINI GOLF", "Sink the ball past the spinning windmill.", "You only have 3 shots - don't touch the blades!", "START");
    else if (state == VICTORY) {
        snprintf(buf, sizeof(buf), "Shots used: %d of %d", shots, MAX_SHOTS);
        drawMessage("VICTORY!", "You sank the ball past the windmill!", buf, "PLAY AGAIN");
    }
    else if (state == GAME_OVER) {
        snprintf(buf, sizeof(buf), "Shots used: %d of %d", shots, MAX_SHOTS);
        drawMessage("GAME OVER", overReason, buf, "RESTART");
    }

    glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST); glEnable(GL_LIGHTING);
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
}

// ----------------------------- display --------------------------------------
void display()
{
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);                                // perspective projection
    glLoadIdentity();
    gluPerspective(55.0, (double)winW / winH, 0.3, 300.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    if (topView) {
        gluLookAt(0, 27, 0, 0, 0, 0, 0, 0, -1);               // overhead view of the whole course
    }
    else {
        float dx = sinf(aim), dz = -cosf(aim);                  // follow camera behind the ball
        gluLookAt(ballX - dx * 6.5f, 4.0f, ballZ - dz * 6.5f,
            ballX + dx * 3.0f, 0.2f, ballZ + dz * 3.0f, 0, 1, 0);
    }

    GLfloat l0[] = { 0.4f, 1.0f, 0.5f, 0.0f };                  // main light (directional)
    GLfloat l1[] = { 0.0f, 7.0f, HOLE_Z, 1.0f }, l1d[] = { 0, -1, 0 };   // spotlight above the hole
    glLightfv(GL_LIGHT0, GL_POSITION, l0);
    glLightfv(GL_LIGHT1, GL_POSITION, l1);
    glLightfv(GL_LIGHT1, GL_SPOT_DIRECTION, l1d);

    drawGolfCourse();
    drawHole();
    drawWindmill();
    drawFlag(0, HOLE_Z, 1.0f, 1.0f, 0.5f, 0.05f);              // hole flag
    drawFlag(0, TEE_Z + 1.5f, 0.5f, 0.15f, 0.5f, 0.95f);        // small tee flag (scaled)
    float tx[] = { -7, -7.5f, -7, 7, 7.5f, 7 }, tz[] = { -8, -1, 7, -6, 1, 8 }, ts[] = { 1.2f, 1.0f, 1.3f, 1.1f, 1.3f, 1.0f };
    for (int i = 0; i < 6; i++) drawTree(tx[i], tz[i], ts[i]);
    drawGolfBall();
    drawAimArrow();

    drawHUD();
    glutSwapBuffers();
}

// ----------------------------- input ----------------------------------------
void handleKeyboard(unsigned char key, int x, int y)
{
    (void)x; (void)y;
    switch (key) {
    case 27: exit(0); break;                                    // ESC
    case ' ':
        if (state == MENU) restartGame(); else launchBall();    // SPACE: start / shoot
        break;
    case 13: if (state != PLAYING) restartGame(); break;        // ENTER
    case 'c': case 'C': changeCamera(); break;
    case 'r': case 'R': if (state != MENU) restartGame(); break;
    }
}

void handleSpecialKeys(int key, int x, int y)
{
    (void)x; (void)y;
    if (!canShoot()) return;                                    // no control while the ball moves
    switch (key) {
    case GLUT_KEY_LEFT:  aim -= 0.04f;   break;
    case GLUT_KEY_RIGHT: aim += 0.04f;   break;
    case GLUT_KEY_UP:    power += 0.03f; break;
    case GLUT_KEY_DOWN:  power -= 0.03f; break;
    }
    aim = clampf(aim, -1.5f, 1.5f);
    power = clampf(power, 0.05f, 1.0f);
}

static void mouseClick(int button, int st, int x, int y)
{
    if (button != GLUT_LEFT_BUTTON || st != GLUT_DOWN || state == PLAYING) return;
    float cx = winW / 2.0f, cy = winH / 2.0f, my = (float)(winH - y);
    if (x >= cx - 110 && x <= cx + 110 && my >= cy - 130 && my <= cy - 76) restartGame();
}

static void reshape(int w, int h)
{
    winW = w; winH = (h > 0) ? h : 1;
    glViewport(0, 0, winW, winH);
}

static void timerFunc(int v)
{
    (void)v;
    int now = glutGet(GLUT_ELAPSED_TIME);
    float dt = (now - lastTime) / 1000.0f;
    lastTime = now;
    if (dt > 0.05f) dt = 0.05f;
    updateGameState(dt);
    glutPostRedisplay();
    glutTimerFunc(16, timerFunc, 0);
}

// ----------------------------- init / main ----------------------------------
void init()
{
    glClearColor(0.5f, 0.75f, 0.95f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_NORMALIZE);                                     // normals stay valid after glScalef
    glShadeModel(GL_SMOOTH);

    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);                                        // main light
    GLfloat a0[] = { 0.35f, 0.38f, 0.45f, 1 }, d0[] = { 0.85f, 0.85f, 0.8f, 1 }, s0[] = { 1, 1, 1, 1 };
    glLightfv(GL_LIGHT0, GL_AMBIENT, a0);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, d0);
    glLightfv(GL_LIGHT0, GL_SPECULAR, s0);

    glEnable(GL_LIGHT1);                                        // spotlight over the hole
    GLfloat d1[] = { 1.0f, 0.8f, 0.45f, 1 }, s1[] = { 1.0f, 0.9f, 0.7f, 1 };
    glLightfv(GL_LIGHT1, GL_DIFFUSE, d1);
    glLightfv(GL_LIGHT1, GL_SPECULAR, s1);
    glLightf(GL_LIGHT1, GL_SPOT_CUTOFF, 30.0f);
    glLightf(GL_LIGHT1, GL_SPOT_EXPONENT, 6.0f);
    glLightf(GL_LIGHT1, GL_LINEAR_ATTENUATION, 0.02f);

    glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, GL_TRUE);

    q = gluNewQuadric();
    gluQuadricNormals(q, GLU_SMOOTH);
    createGrassTexture();
    restartGame();
    state = MENU;                                               // show the start screen first
}

int main(int argc, char** argv)
{
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGB | GLUT_DEPTH);
    glutInitWindowSize(winW, winH);
    glutCreateWindow("3D Mini Golf - Windmill Challenge");
    init();
    glutDisplayFunc(display);
    glutReshapeFunc(reshape);
    glutKeyboardFunc(handleKeyboard);
    glutSpecialFunc(handleSpecialKeys);
    glutMouseFunc(mouseClick);
    lastTime = glutGet(GLUT_ELAPSED_TIME);
    glutTimerFunc(16, timerFunc, 0);
    glutMainLoop();
    return 0;
}