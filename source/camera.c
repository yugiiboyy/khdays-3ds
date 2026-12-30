/* Kamera und Bewegung nach Art von Kingdom Hearts II (optionen.txt: kh2_kamera): die Kamera des PC-Ports
 * (runtime/camera, MIT), dazu stufenlos laufen mit dem Circle Pad und umsehen mit dem C-Stick. */
#include <3ds.h>
#include <math.h>
#include "../build/port/host/app/host.h"
#include "../build/port/runtime/input/analog.h"
#include "kh3ds.h"

int kh_kh2_camera = 1;

extern int GetEntryField20ByIndex(int index);
extern int QueryActiveStateOrDelegate(void);
extern int __real_Pad_Sample(void);

/* KH2: gehen mit 2, laufen mit 8 je Tick; laufen ab 80 % Ausschlag */
enum { RUN_FROM = 80, WALK = 25 };

static KhdaysInputSnapshot now, last;
static u32 frames;
static circlePosition pad, look;

static s16 axis(int v, int dead, int full)
{
    const int n = v < 0 ? -v : v;
    int out;
    if (n <= dead) {
        return 0;
    }
    out = n >= full ? 32767 : (n - dead) * 32767 / (full - dead);
    return (s16)(v < 0 ? -out : out);
}

/* `keys`: Tasten einschliesslich der Testschritte; deren Stickrichtungen zaehlen als voller Ausschlag */
void kh_sticks_scan(u32 keys)
{
    static int ready;
    if (!ready) {
        ready = 1;
        irrstInit();
    }
    hidCircleRead(&pad);
    irrstScanInput();
    irrstCstickRead(&look);
    if (keys & (KEY_CPAD_LEFT | KEY_CPAD_RIGHT)) pad.dx = pad.dx != 0 ? pad.dx : keys & KEY_CPAD_RIGHT ? 156 : -156;
    if (keys & (KEY_CPAD_UP | KEY_CPAD_DOWN)) pad.dy = pad.dy != 0 ? pad.dy : keys & KEY_CPAD_UP ? 156 : -156;
    if (keys & (KEY_CSTICK_LEFT | KEY_CSTICK_RIGHT)) look.dx = look.dx != 0 ? look.dx : keys & KEY_CSTICK_RIGHT ? 156 : -156;
    if (keys & (KEY_CSTICK_UP | KEY_CSTICK_DOWN)) look.dy = look.dy != 0 ? look.dy : keys & KEY_CSTICK_UP ? 156 : -156;
}

int __wrap_Pad_Sample(void)
{
    last = now;
    now.generation = ++frames;
    now.enhancements = kh_kh2_camera ? KHDAYS_ENH_KH2_CAMERA | KHDAYS_ENH_ANALOG_MOVEMENT | KHDAYS_ENH_ANALOG_CAMERA : 0;
    now.move_x = axis(pad.dx, 24, 145);
    now.move_y = axis(pad.dy, 24, 145);
    now.camera_x = axis(look.dx, 16, 110);
    now.camera_y = axis(look.dy, 16, 110);
    now.run_threshold = RUN_FROM;
    now.walk_speed = WALK;
    return __real_Pad_Sample();
}

const KhdaysInputSnapshot *khdays_input_snapshot(void) { return &now; }
const KhdaysInputSnapshot *khdays_input_previous_snapshot(void) { return &last; }
u32 khdays_input_game_frames(void) { return frames; }

void khdays_controls_camera_look(float *x, float *y)
{
    const float cx = (float)now.camera_x / 32767.0f, cy = (float)now.camera_y / 32767.0f;
    *x = cx;
    *y = cy;
}
void khdays_controls_first_person_look(float *x, float *y) { khdays_controls_camera_look(x, y); }

static int stick_moves(int actor)
{
    return (last.enhancements & KHDAYS_ENH_ANALOG_MOVEMENT) != 0 && (last.move_x != 0 || last.move_y != 0)
        && actor == GetEntryField20ByIndex(QueryActiveStateOrDelegate());
}

int khdays_controls_move_heading(int actor, int heading)
{
    if (heading != -1 && stick_moves(actor)) {
        return khdays_analog_heading_turned(khdays_analog_heading(last.move_x, last.move_y), heading);
    }
    return heading;
}

/* Gehen: Tempo, Bildfolge der Bewegung und der Anteil fuer die KH2-Figur (deren Gehbewegung) */
static struct { int actor, rate, walk; u32 frame; } walking;

int khdays_controls_move_rate(int actor, int rate)
{
    extern int kh2_run_rate(int actor, int rate); /* kh2_combat.c */
    int walk = rate = kh2_run_rate(actor, rate);
    if (rate > 0 && stick_moves(actor)) {
        walk = khdays_analog_rate(rate, khdays_analog_tilt(last.move_x, last.move_y), last.run_threshold, last.walk_speed);
    }
    if (walk < rate) {
        walking.actor = actor;
        walking.rate = rate;
        walking.walk = walk;
        walking.frame = frames;
    } else if (walking.actor == actor) {
        walking.actor = 0;
    }
    return walk;
}

int khdays_controls_move_anim(int actor, int scale)
{
    extern int kh2_run_anim(int actor, int scale); /* kh2_combat.c */
    scale = kh2_run_anim(actor, scale);
    if (walking.actor == actor && walking.frame == frames) {
        return (int)((s64)scale * walking.walk / walking.rate);
    }
    return scale;
}

int khdays_controls_walk_share(unsigned node)
{
    if (walking.actor != 0 && frames - walking.frame <= 1u && *(const u32 *)(walking.actor + 0x20) == node) {
        return (int)((s64)walking.walk * 4096 / walking.rate);
    }
    return 0;
}

/* --- Schultertasten ---------------------------------------------------------------------------------
 * KH2: R visiert mit einem Druck an und loest wieder, ZR und ZL wechseln das Ziel; die Kamera dreht nur der C-Stick.
 * Days verlangt zwei Druecke auf R binnen 9 Bildern und setzt mit R und L zugleich die Kamera zurueck. */
extern unsigned short gPadHeld, gPadPressed;
extern void *Ov002_Camera_UpdateFollow(void), *Ov002_TickLockedCamera(void);
extern u8 data_0204be04;

typedef void *(*CameraStep)(void);

/* Bildwinkel beim Spielen: die 60 Grad des DS sind auf dem breiten Bild 88 Grad quer, Boden und Waende ziehen sich am Rand auseinander.
 * Gilt nur fuer die Kamera hinter Roxas; Skripte und Zwischenszenen bekommen den ihren zurueck. */
int kh_camera_angle = 52;

static void set_angle(void *next)
{
    extern char *NNSi_FndGetCurrentRootHeap(void);
    u32 *const projection = (u32 *)NNSi_FndGetCurrentRootHeap(); /* beginnt mit sin und cos des halben Winkels (Projection_LoadDefaults) */
    /* NULL: die Kamera macht im naechsten Bild so weiter */
    const int ours = kh_kh2_camera && (next == NULL || next == (void *)Ov002_Camera_UpdateFollow || next == (void *)Ov002_TickLockedCamera);
    const float half = (float)(ours && kh_camera_angle >= 40 ? kh_camera_angle : 60) * 0.5f * 0.0174532925f;
    projection[0] = (u32)(sinf(half) * 4096.0f + 0.5f);
    projection[1] = (u32)(cosf(half) * 4096.0f + 0.5f);
}

static void *without_shoulders(CameraStep step)
{
    const unsigned short held = gPadHeld, pressed = gPadPressed;
    void *next;
    if (!kh_kh2_camera) {
        return step();
    }
    gPadHeld = (unsigned short)(held & ~0x300u);
    gPadPressed = (unsigned short)(pressed & ~0x300u);
    next = step();
    gPadHeld = held;
    gPadPressed = pressed;
    set_angle(next);
    return next;
}

void *__wrap_Ov002_Camera_UpdateFollow(void)
{
    extern void *__real_Ov002_Camera_UpdateFollow(void);
    return without_shoulders(__real_Ov002_Camera_UpdateFollow);
}

void *__wrap_Ov002_TickLockedCamera(void)
{
    extern void *__real_Ov002_TickLockedCamera(void);
    return without_shoulders(__real_Ov002_TickLockedCamera);
}

int __wrap_Ov022_ReadSelectionInput(void)
{
    extern int __real_Ov022_ReadSelectionInput(void);
    extern char *NNSi_FndGetCurrentRootHeap(void);
    extern void *Ov022_PickSelectorTarget(int mask);
    extern void Ov022_SetSelectionEnabled(int enabled);
    extern u32 kh_input_take_zlr(void);
    char *const c = NNSi_FndGetCurrentRootHeap(); /* Ov022SelectionController */
    const u32 turn = kh_input_take_zlr();
    const unsigned short held = gPadHeld, pressed = gPadPressed;
    const int locked = (*(u32 *)c & 4) != 0;
    int result;
    if (!kh_kh2_camera) {
        return __real_Ov022_ReadSelectionInput();
    }
    /* der Abstand zum vorigen Druck zaehlt nicht mehr: jeder Druck gilt als der zweite */
    *(int *)(c + 0x38) = 0;
    /* L allein wechselt in Days das Ziel; hier tun es ZR und ZL */
    gPadHeld = (unsigned short)(held & ~0x200u);
    gPadPressed = (unsigned short)(pressed & ~0x200u);
    result = __real_Ov022_ReadSelectionInput();
    gPadHeld = held;
    gPadPressed = pressed;
    if (turn != 0 && locked && (*(u32 *)c & 0xc) == 4 && !(pressed & 0x100) && data_0204be04 == 0 && *(int *)(c + 0x230) == 0) {
        const int side = turn & KEY_ZR ? 0x100 : 0x200;
        int found = 0, tries = 30;
        /* am Rand geht es auf der anderen Seite weiter: erst das naechste Ziel auf der gedrueckten Seite,
         * sonst schrittweise bis zum letzten auf der Gegenseite */
        for (int way = side; tries > 0; --tries) {
            *(int *)(c + 0x20) = 0x9000; /* Suchweite wie im Spiel */
            *(int *)(c + 0x24) = -1;
            *(int *)(c + 0x28) = 0;
            if (Ov022_PickSelectorTarget(way) != NULL) {
                found = 1;
                if (way == side) {
                    break;
                }
            } else if (way == side) {
                way = side ^ 0x300;
            } else {
                break;
            }
        }
        if (found) {
            Ov022_SetSelectionEnabled(1);
        }
    }
    return result;
}

/* Steuerung "Typ B" und die Kommandoliste nur mit X gehoeren zur DS-Belegung: Typ B schaltet die Kamera nach KH2 samt C-Stick ab.
 * Spielstaende vom DS bringen beides mit; mit kh2_kamera gilt fuer jeden Spielstand dieselbe Steuerung. Gespeichert bleibt, was darin steht. */
int __wrap_GameState_GetField(int at, int bits)
{
    extern int __real_GameState_GetField(int at, int bits);
    if (kh_kh2_camera && bits == 1 && (at == 0x37c4 || at == 0x37c6)) {
        return 0;
    }
    return __real_GameState_GetField(at, bits);
}
