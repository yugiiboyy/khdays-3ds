/* Verformt die KH2-Figuren auf Kern 2: je Gelenk eine fertige Matrix bis zum Bildschirm, je Ecke nur noch vier Zeilen.
 * Den Rand schneidet und die Rueckseiten verwirft der Grafikchip. Jede 3D-Liste hat ihren eigenen Speicher, reihum. */
#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#include "gpu.h"
#include "kh3ds.h"
#include "skin.h"

#define ARENA 0xe0000u
#define DRAWS 160
#define QUEUE 256 /* Zweierpotenz */

struct KhSkin {
    int n, count, njoints;
    int upto[4];       /* Ecken mit einem Gewicht, bis zweien, bis dreien, allen */
    u16 *joints;       /* die benutzten Gelenke des Modells */
    u16 *indices;      /* linear */
    KhSkinVert *verts; /* joint[] zaehlt hier in `joints` */
};

typedef struct Job {
    const KhSkin *s;
    const float *skin; /* 12 je benutztem Gelenk, zeilenweise */
    KhVtx *out;
    float clip[16], uv[4];
    KhSkinLight light;
    u8 table[128];
    int alpha;
} Job;

static struct Arena {
    u8 *memory;
    u32 used, last; /* last: Nummer der letzten Arbeit fuer diese Liste */
    int ndraws, jobs;
    KhSkinDraw draws[DRAWS];
} arenas[KH_SKIN_LISTS];
static Job queue[QUEUE];
static volatile u32 asked, finished; /* fortlaufende Nummern */
static int now, started;
static LightEvent work, ready;
u64 kh_skin_ticks, kh_skin_waited;
u32 kh_skin_verts;

KhSkin *kh_skin_make(const KhSkinVert *verts, int n, const uint16_t *indices, int count, int joints)
{
    KhSkin *s = calloc(1, sizeof(*s));
    u16 *place = malloc((size_t)n * 2 + 2), *local = malloc((size_t)joints * 2 + 2);
    int at = 0;
    if (s == NULL || place == NULL || local == NULL) goto fail;
    s->n = n;
    s->count = count;
    s->verts = malloc((size_t)n * sizeof(KhSkinVert) + 1);
    s->joints = malloc((size_t)joints * 2 + 2);
    s->indices = linearAlloc((size_t)count * 2 + 2);
    if (s->verts == NULL || s->joints == NULL || s->indices == NULL) goto fail;
    memset(local, 0xff, (size_t)joints * 2);
    for (int k = 1; k <= 4; ++k) {
        for (int i = 0; i < n; ++i) {
            const KhSkinVert *v = &verts[i];
            const int weights = v->weight[1] <= 0 ? 1 : v->weight[2] <= 0 ? 2 : v->weight[3] <= 0 ? 3 : 4;
            KhSkinVert *o;
            if (weights != k) continue;
            o = &s->verts[at];
            *o = *v;
            for (int w = 0; w < 4; ++w) {
                const int j = w < k ? v->joint[w] : v->joint[0];
                if (j >= joints) goto fail;
                if (local[j] == 0xffff) {
                    local[j] = (u16)s->njoints;
                    s->joints[s->njoints++] = (u16)j;
                }
                o->joint[w] = local[j];
            }
            place[i] = (u16)at++;
        }
        s->upto[k - 1] = at;
    }
    for (int i = 0; i < count; ++i) s->indices[i] = place[indices[i]];
    GSPGPU_FlushDataCache(s->indices, (u32)count * 2);
    free(place);
    free(local);
    return s;
fail:
    free(place);
    free(local);
    kh_skin_free(s);
    return NULL;
}

static void destroy(void *skin)
{
    KhSkin *s = skin;
    free(s->verts);
    free(s->joints);
    if (s->indices != NULL) linearFree(s->indices);
    free(s);
}

void kh_skin_free(KhSkin *s) { if (s != NULL) kh_later(destroy, s); }

/* Freigeben, wenn keine Liste und kein Bild des Grafikchips mehr darauf zeigen kann: nach einer Runde durch alle Listen. */
static struct { void (*call)(void *); void *with; u32 when; } grave[256];
static int ngrave;
static u32 rounds;
u32 kh_skin_round(void) { return rounds; }

int kh_later_waiting(void) { return ngrave; }

static void bury(int all)
{
    int kept = 0;
    for (int i = 0; i < ngrave; ++i) {
        if (all || rounds - grave[i].when > KH_SKIN_LISTS) grave[i].call(grave[i].with);
        else grave[kept++] = grave[i];
    }
    ngrave = kept;
}

void kh_later(void (*call)(void *), void *with)
{
    if (ngrave == 256) bury(1);
    grave[ngrave].call = call;
    grave[ngrave].with = with;
    grave[ngrave++].when = rounds;
}

/* --- Kern 2 ------------------------------------------------------------------------------- */

typedef struct Joint {
    float dir[4][3], half[4][3];
} Joint;
typedef struct Place { float m[16]; } Place; /* vier Zeilen: x, y, z, w; dicht beisammen, damit sie in den Cache passen */

static inline u8 byte(float v)
{
    const int i = (int)v;
    return (u8)(i < 0 ? 0 : i > 255 ? 255 : i);
}

static void prepare_joint(const Job *job, int at, Place *to, Joint *o)
{
    const float *m = job->skin + at * 12, *c = job->clip;
    const float size = m[0] * m[0] + m[4] * m[4] + m[8] * m[8];
    const float k = size > 1e-12f ? 1.0f / __builtin_sqrtf(size) : 0;
    for (int r = 0; r < 4; ++r, c += 4) {
        for (int i = 0; i < 4; ++i) {
            to->m[r * 4 + i] = c[0] * m[i] + c[1] * m[4 + i] + c[2] * m[8 + i] + (i == 3 ? c[3] : 0);
        }
    }
    for (int l = 0; l < job->light.lights; ++l) {
        const float *d = job->light.dir[l], *h = job->light.half[l];
        for (int i = 0; i < 3; ++i) {
            o->dir[l][i] = -(d[0] * m[i] + d[1] * m[4 + i] + d[2] * m[8 + i]) * k;
            o->half[l][i] = -(h[0] * m[i] + h[1] * m[4 + i] + h[2] * m[8 + i]) * k;
        }
    }
}

#define DOT(a, b) ((a)[0] * (b)[0] + (a)[1] * (b)[1] + (a)[2] * (b)[2])

static inline __attribute__((always_inline)) void bend(const Job *job, const Place *places, const Joint *joints, const KhSkinVert *v, KhVtx *o, int weights)
{
    const KhSkinLight *const g = &job->light;
    const float x = v->p[0], y = v->p[1], z = v->p[2];
    float r = g->base[0], gr = g->base[1], b = g->base[2];
    float n[3] = {0, 0, 0};
    float p[4] = {0, 0, 0, 0};
    for (int w = 0; w < weights; ++w) {
        const float *const m = places[v->joint[w]].m;
        if (weights == 1) {
            for (int i = 0; i < 4; ++i) p[i] = m[4 * i] * x + m[4 * i + 1] * y + m[4 * i + 2] * z + m[4 * i + 3];
        } else {
            const float k = v->weight[w];
            for (int i = 0; i < 4; ++i) p[i] += k * (m[4 * i] * x + m[4 * i + 1] * y + m[4 * i + 2] * z + m[4 * i + 3]);
        }
    }
    o->x = p[0];
    o->y = p[1];
    o->z = p[2];
    o->w = p[3];
    (void)n;
    for (int l = 0; l < g->lights; ++l) {
        float d = 0, s = 0;
        for (int w = 0; w < weights; ++w) {
            const Joint *const j = &joints[v->joint[w]];
            const float k = weights == 1 ? 1.0f : v->weight[w];
            d += k * DOT(j->dir[l], v->n);
            if (g->shine) s += k * DOT(j->half[l], v->n);
        }
        if (d > 0) {
            r += g->diffuse[l][0] * d;
            gr += g->diffuse[l][1] * d;
            b += g->diffuse[l][2] * d;
        }
        if (s > 0) {
            s *= s;
            s = s > 1 ? 1 : s;
            if (g->table != NULL) {
                const int i = (int)(s * 128.0f);
                s = (float)job->table[i > 127 ? 127 : i] / 256.0f;
            }
            r += g->specular[l][0] * s;
            gr += g->specular[l][1] * s;
            b += g->specular[l][2] * s;
        }
    }
    r = r > 255 ? 255 : r;
    gr = gr > 255 ? 255 : gr;
    b = b > 255 ? 255 : b;
    o->rgba[0] = byte(r * (float)v->rgba[0] * (1.0f / 255.0f));
    o->rgba[1] = byte(gr * (float)v->rgba[1] * (1.0f / 255.0f));
    o->rgba[2] = byte(b * (float)v->rgba[2] * (1.0f / 255.0f));
    o->rgba[3] = (u8)(job->alpha * v->rgba[3] / 255);
    o->u = v->u * job->uv[0] + job->uv[1];
    o->v = v->v * job->uv[2] + job->uv[3];
}

/* ohne Lichter, so zeichnet Days fast alle Figuren: die Farbe steht fest, es bleiben vier Zeilen je Gewicht */
static inline __attribute__((always_inline)) void bend_plain(const Job *job, const Place *places, const u32 *base, const KhSkinVert *v, KhVtx *o, int weights)
{
    const float x = v->p[0], y = v->p[1], z = v->p[2];
    const float *m = places[v->joint[0]].m;
    float a, b, c, d;
    __builtin_prefetch(v + 2);
    if (weights == 1) {
        a = m[0] * x + m[1] * y + m[2] * z + m[3];
        b = m[4] * x + m[5] * y + m[6] * z + m[7];
        c = m[8] * x + m[9] * y + m[10] * z + m[11];
        d = m[12] * x + m[13] * y + m[14] * z + m[15];
    } else {
        float k = v->weight[0], kx = k * x, ky = k * y, kz = k * z;
        a = m[0] * kx + m[1] * ky + m[2] * kz + m[3] * k;
        b = m[4] * kx + m[5] * ky + m[6] * kz + m[7] * k;
        c = m[8] * kx + m[9] * ky + m[10] * kz + m[11] * k;
        d = m[12] * kx + m[13] * ky + m[14] * kz + m[15] * k;
        for (int w = 1; w < weights; ++w) {
            m = places[v->joint[w]].m;
            k = v->weight[w], kx = k * x, ky = k * y, kz = k * z;
            a += m[0] * kx + m[1] * ky + m[2] * kz + m[3] * k;
            b += m[4] * kx + m[5] * ky + m[6] * kz + m[7] * k;
            c += m[8] * kx + m[9] * ky + m[10] * kz + m[11] * k;
            d += m[12] * kx + m[13] * ky + m[14] * kz + m[15] * k;
        }
    }
    o->x = a;
    o->y = b;
    o->z = c;
    o->w = d;
    if (base == NULL) {
        memcpy(o->rgba, v->rgba, 4);
    } else {
        for (int n = 0; n < 4; ++n) o->rgba[n] = (u8)(v->rgba[n] * base[n] >> 8);
    }
    o->u = v->u * job->uv[0] + job->uv[1];
    o->v = v->v * job->uv[2] + job->uv[3];
}

static void run_plain(const Job *job, const Place *places)
{
    const KhSkin *const s = job->s;
    const KhSkinVert *const v = s->verts;
    KhVtx *const o = job->out;
    u32 colour[4];
    const u32 *base = colour;
    int i = 0;
    for (int c = 0; c < 4; ++c) colour[c] = ((u32)(c < 3 ? byte(job->light.base[c]) : byte((float)job->alpha)) * 257 + 255) >> 8; /* 0..256 */
    if (colour[0] == 256 && colour[1] == 256 && colour[2] == 256 && colour[3] == 256) base = NULL;
    for (; i < s->upto[0]; ++i) bend_plain(job, places, base, &v[i], &o[i], 1);
    for (; i < s->upto[1]; ++i) bend_plain(job, places, base, &v[i], &o[i], 2);
    for (; i < s->upto[2]; ++i) bend_plain(job, places, base, &v[i], &o[i], 3);
    for (; i < s->upto[3]; ++i) bend_plain(job, places, base, &v[i], &o[i], 4);
}

static void run(const Job *job)
{
    static Joint joints[512];
    static Place places[512];
    const KhSkin *const s = job->s;
    const KhSkinVert *const v = s->verts;
    KhVtx *const o = job->out;
    int i = 0;
    for (int j = 0; j < s->njoints; ++j) prepare_joint(job, j, &places[j], &joints[j]);
    if (job->light.lights == 0) {
        run_plain(job, places);
        i = s->n;
    }
    for (; i < s->upto[0]; ++i) bend(job, places, joints, &v[i], &o[i], 1);
    for (; i < s->upto[1]; ++i) bend(job, places, joints, &v[i], &o[i], 2);
    for (; i < s->upto[2]; ++i) bend(job, places, joints, &v[i], &o[i], 3);
    for (; i < s->upto[3]; ++i) bend(job, places, joints, &v[i], &o[i], 4);
    GSPGPU_FlushDataCache(o, (u32)s->n * sizeof(KhVtx));
    kh_skin_verts += (u32)s->n;
}

static void worker(void *unused)
{
    (void)unused;
    for (;;) {
        while (finished != asked) {
            const u64 began = svcGetSystemTick();
            __dmb();
            run(&queue[finished % QUEUE]);
            __dmb();
            kh_skin_ticks += svcGetSystemTick() - began;
            ++finished;
            LightEvent_Signal(&ready);
        }
        LightEvent_Wait(&work);
        if (kh_leaving) return;
    }
}

int kh_skin_start(void)
{
    s32 priority = 0x30;
    if (started) return started > 0;
    started = -1;
    for (int i = 0; i < KH_SKIN_LISTS; ++i) {
        arenas[i].memory = linearAlloc(ARENA);
        if (arenas[i].memory == NULL) return 0;
    }
    LightEvent_Init(&work, RESET_ONESHOT);
    LightEvent_Init(&ready, RESET_ONESHOT);
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    if (kh_thread("Figuren", worker, &work, 0x4000, priority, 2) == NULL) {
        kh_log("KH2-Figuren: kein zweiter Kern, der Hauptkern verformt");
        return 0;
    }
    started = 1;
    return 1;
}

/* --- Hauptkern ---------------------------------------------------------------------------- */

static void wait_for(u32 number)
{
    if ((s32)(finished - number) < 0) {
        const u64 began = svcGetSystemTick();
        while ((s32)(finished - number) < 0) LightEvent_WaitTimeout(&ready, 1000000);
        kh_skin_waited += svcGetSystemTick() - began;
    }
}

void kh_skin_wait(int list) { if (started > 0) wait_for(arenas[list].last); }

void kh_skin_list(int list)
{
    now = list;
    if (started > 0) wait_for(arenas[list].last);
    ++rounds;
    bury(0);
    arenas[list].used = 0;
    arenas[list].ndraws = 0;
}

int kh_skin_shadow(int number, const float drop[4], const float plane[4])
{
    struct Arena *const a = &arenas[now];
    KhSkinDraw *d;
    if (a->ndraws == DRAWS) return -1;
    d = &a->draws[a->ndraws];
    *d = a->draws[number];
    d->shadow = 1;
    memcpy(d->drop, drop, sizeof(d->drop));
    memcpy(d->plane, plane, sizeof(d->plane));
    return a->ndraws++;
}

const KhSkinDraw *kh_skin_get(int list, int number) { return &arenas[list].draws[number]; }

int kh_skin_draw(const KhSkin *s, const float *skin, int joints, const float clip[16], const KhSkinLight *light,
                 const float uv[4], int alpha)
{
    struct Arena *const a = &arenas[now];
    const u32 verts = ((u32)s->n * sizeof(KhVtx) + 31) & ~31u, need = verts + (u32)s->njoints * 48;
    Job *job;
    float *to;
    if (started <= 0 || s->njoints > 512 || a->ndraws == DRAWS || a->used + need > ARENA) return -1;
    if (asked - finished >= QUEUE - 1) wait_for(asked - QUEUE / 2);
    job = &queue[asked % QUEUE];
    job->s = s;
    job->out = (KhVtx *)(a->memory + a->used);
    job->skin = to = (float *)(a->memory + a->used + verts);
    for (int i = 0; i < s->njoints; ++i, to += 12) {
        const float *m = skin + 16 * (s->joints[i] < joints ? s->joints[i] : 0);
        for (int r = 0; r < 3; ++r) {
            to[r * 4] = m[r];
            to[r * 4 + 1] = m[4 + r];
            to[r * 4 + 2] = m[8 + r];
            to[r * 4 + 3] = m[12 + r];
        }
    }
    memcpy(job->clip, clip, sizeof(job->clip));
    memcpy(job->uv, uv, sizeof(job->uv));
    job->light = *light;
    if (light->table != NULL) memcpy(job->table, light->table, sizeof(job->table));
    job->alpha = alpha;
    a->used += (need + 31) & ~31u;
    a->draws[a->ndraws] = (KhSkinDraw){.verts = job->out, .indices = s->indices, .count = s->count};
    __dmb();
    a->last = ++asked;
    LightEvent_Signal(&work);
    return a->ndraws++;
}
