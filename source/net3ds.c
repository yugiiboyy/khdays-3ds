/* Der Funk fuer runtime/net/net_session.c: statt UDP im Heimnetz der lokale Funk des 3DS (UDS, wie bei Spielen mit
 * mehreren Konsolen). Die Sitzung denkt weiter in Adressen; hier ist
 *   10.0.x.x (aus der Funkadresse) ein Raum, den die Suche gefunden hat, und nach dem Verbinden dessen Gastgeber,
 *   10.1.0.n beim Gastgeber der Gast mit der Knotennummer n.
 * Die Ankuendigung eines Raums (ANNOUNCE an die Gruppe) steht im Funksignal des Netzes (hoechstens 200 Byte). Alles
 * Langsame (suchen, verbinden, oeffnen) macht ein eigener Faden; die Sitzung wiederholt, was unterwegs verloren geht. */
#include <3ds.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "kh3ds.h"
#include "../../khdays-port/port/host/net/net.h"
#include <SDL3/SDL.h>

#define COMM_ID 0x358D2A10u /* nur dieser Port hoert auf diese Nummer */
#define CHANNEL 1
#define SHARED 0x20000
#define RECEIVE 0xC000
#define GROUP 0xefff2352u
#define PART 1472u          /* Nutzdaten je Funkpaket, davor 4 Byte: Nummer, Teile, Kennung */
#define LARGEST 16384u
#define PORT 35820
#define ROOMS 8
#define NODES 16
enum { K_ANNOUNCE = 1, K_GONE, K_LEAVE = 10 };
enum { IDLE, HOSTING, GUEST };

volatile int kh_net_scanning; /* net_session.c: das Spiel sucht Raeume */

struct KhdaysUdp { int lobby; };
typedef struct Packet {
    struct Packet *next;
    unsigned int ip, size;
    unsigned char data[];
} Packet;
typedef struct { Packet *first, **last; int count; } Queue;

static struct KhdaysUdp session = {0}, lobby = {1};
static LightLock lock;
static LightEvent wake, arrived;
static int ready, opened;
static volatile int running;
static Thread worker;
static Queue out, in[2];
static unsigned char advert[200];
static unsigned int advert_size;
static int want_host, advert_new;
static unsigned int want_guest; /* Adresse des Raums, dem wir beitreten wollen */
static udsNetworkStruct found[ROOMS];
static unsigned int found_ip[ROOMS];
static unsigned char found_data[ROOMS][200];
static unsigned int found_size[ROOMS];
static u64 found_at[ROOMS]; /* zuletzt gehoert */
static int found_next;
static udsBindContext bound;
static struct { unsigned char *data; unsigned int size, id, next; } parts[NODES + 1];

SDL_Thread *kh_net_thread(int (*run)(void *), void *arg)
{
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    return (SDL_Thread *)threadCreate((ThreadFunc)(void *)run, arg, 0x8000, priority - 2, -2, false);
}

static void put(Queue *q, unsigned int ip, const void *data, unsigned int size)
{
    Packet *p = (Packet *)malloc(sizeof(*p) + size);
    if (p == NULL) return;
    p->next = NULL;
    p->ip = ip;
    p->size = size;
    memcpy(p->data, data, size);
    LightLock_Lock(&lock);
    if (q->count >= 512) { /* niemand nimmt sie ab: das aelteste faellt weg, die Sitzung schickt es wieder */
        Packet *old = q->first;
        q->first = old->next;
        if (q->first == NULL) q->last = &q->first;
        --q->count;
        free(old);
    }
    *q->last = p;
    q->last = &p->next;
    ++q->count;
    LightLock_Unlock(&lock);
}
static Packet *take(Queue *q)
{
    Packet *p;
    LightLock_Lock(&lock);
    p = q->first;
    if (p != NULL) {
        q->first = p->next;
        if (q->first == NULL) q->last = &q->first;
        --q->count;
    }
    LightLock_Unlock(&lock);
    return p;
}
static void drain(Queue *q)
{
    Packet *p;
    while ((p = take(q)) != NULL) free(p);
}

/* --- der Faden ------------------------------------------------------------------------------------- */

static void forget_parts(void)
{
    for (int i = 0; i <= NODES; ++i) {
        free(parts[i].data);
        memset(&parts[i], 0, sizeof(parts[i]));
    }
}

static void send_node(u16 node, const unsigned char *data, unsigned int size)
{
    static unsigned char frame[PART + 4];
    static unsigned char id;
    const unsigned int count = size == 0 ? 1 : (size + PART - 1) / PART;
    if (size > LARGEST) return;
    ++id;
    for (unsigned int i = 0; i < count; ++i) {
        const unsigned int n = size - i * PART < PART ? size - i * PART : PART;
        Result r;
        frame[0] = (unsigned char)i;
        frame[1] = (unsigned char)count;
        frame[2] = id;
        frame[3] = 0;
        memcpy(frame + 4, data + i * PART, n);
        r = udsSendTo(node, CHANNEL, UDS_SENDFLAG_Default, frame, n + 4);
        if (UDS_CHECK_SENDTO_FATALERROR(r)) {
            static int told;
            if (told++ < 10) kh_log("Funk: Senden an %u: %08lx", node, r);
            return;
        }
    }
}

static int receive_all(int mode, unsigned int host)
{
    static u32 frame[(UDS_DATAFRAME_MAXSIZE + 8) / 4];
    int any = 0;
    for (int n = 0; n < 64; ++n) {
        const unsigned char *f = (const unsigned char *)frame;
        size_t got = 0;
        u16 node = 0;
        unsigned int ip, size;
        if (R_FAILED(udsPullPacket(&bound, frame, UDS_DATAFRAME_MAXSIZE, &got, &node)) || got == 0) break;
        if (got < 4 || node == 0 || node > NODES || f[1] == 0) continue;
        ip = mode == HOSTING ? 0x0a010000u | node : host;
        size = (unsigned int)got - 4;
        if (f[1] == 1) {
            put(&in[0], ip, f + 4, size);
            any = 1;
            continue;
        }
        if (f[0] == 0) {
            if (parts[node].data == NULL) parts[node].data = (unsigned char *)malloc(LARGEST);
            parts[node].size = 0;
            parts[node].id = f[2];
            parts[node].next = 0;
        }
        if (parts[node].data == NULL || parts[node].id != f[2] || parts[node].next != f[0] || parts[node].size + size > LARGEST) continue;
        memcpy(parts[node].data + parts[node].size, f + 4, size);
        parts[node].size += size;
        if (++parts[node].next == f[1]) {
            put(&in[0], ip, parts[node].data, parts[node].size);
            any = 1;
        }
    }
    return any;
}

static void scan(void)
{
    static u32 *space;
    udsNetworkScanInfo *list = NULL;
    size_t total = 0;
    Result r;
    if (space == NULL) space = (u32 *)malloc(0x4000);
    if (space == NULL) return;
    memset(space, 0, 0x4000);
    r = udsScanBeacons(space, 0x4000, &list, &total, COMM_ID, 0, NULL, false);
    if (R_FAILED(r)) {
        static int told;
        if (told++ < 5) kh_log("Funk: Suche: %08lx", r);
        return;
    }
    for (size_t i = 0; i < total; ++i) {
        const udsNetworkStruct *n = &list[i].network;
        const unsigned int ip = 0x0a000000u | (unsigned int)n->host_macaddress[4] << 8 | n->host_macaddress[5];
        unsigned char data[200];
        size_t size = 0;
        int at = 0;
        if (R_FAILED(udsGetNetworkStructApplicationData(n, data, sizeof(data), &size)) || size < 36) continue;
        while (at < ROOMS && found_ip[at] != ip) ++at;
        if (at == ROOMS) {
            at = found_next;
            found_next = (found_next + 1) % ROOMS;
            kh_log("Funk: ein Raum gefunden (Kanal %u, %u von %u Konsolen)", n->channel, n->total_nodes, n->max_nodes);
        }
        found[at] = *n;
        found_ip[at] = ip;
        memcpy(found_data[at], data, size);
        found_size[at] = (unsigned int)size;
        found_at[at] = osGetTime();
    }
    free(list);
}
/* Das Spiel streicht einen Raum aus seiner Liste, von dem es kurz nichts hoert, und eine Suche ueberhoert auch mal
 * ein Signal: jeder Raum meldet sich, bis er wirklich ein paar Sekunden still ist. */
static void repeat(u64 now)
{
    for (int i = 0; i < ROOMS; ++i)
        if (found_ip[i] != 0 && now - found_at[i] < 4000) put(&in[1], found_ip[i], found_data[i], found_size[i]);
}

static void run(void *unused)
{
    int mode = IDLE;
    unsigned int host = 0, failed = 0;
    u64 scanned = 0, looked = 0, retry = 0, told = 0;
    (void)unused;
    while (running || out.count > 0) {
        const u64 now = osGetTime();
        Packet *p;
        int any = 0;
        if (mode == HOSTING && !want_host && out.count == 0) {
            svcSleepThread(30000000); /* der Abschied soll noch ankommen */
            udsDestroyNetwork();
            udsUnbind(&bound);
            forget_parts();
            mode = IDLE;
            kh_log("Funk: Raum geschlossen");
        }
        if (mode == GUEST && (want_guest != host || kh_net_scanning) && out.count == 0) {
            svcSleepThread(30000000);
            udsDisconnectNetwork();
            udsUnbind(&bound);
            forget_parts();
            if (want_guest == host) want_guest = 0;
            mode = IDLE;
            host = 0;
            kh_log("Funk: getrennt");
        }
        if (mode == IDLE && want_host && running && now >= retry) {
            udsNetworkStruct n;
            unsigned char data[200];
            unsigned int size, most = 4;
            Result r;
            LightLock_Lock(&lock);
            size = advert_size;
            memcpy(data, advert, size);
            advert_new = 0;
            LightLock_Unlock(&lock);
            udsGenerateDefaultNetworkStruct(&n, COMM_ID, 0, (u8)most);
            r = udsCreateNetwork(&n, "KHDays3DS", 10, &bound, CHANNEL, RECEIVE);
            if (R_SUCCEEDED(r)) {
                mode = HOSTING;
                r = udsSetApplicationData(data, size);
                kh_log("Funk: Raum offen (%u Byte im Signal, %08lx)", size, r);
            } else {
                kh_log("Funk: Raum laesst sich nicht oeffnen: %08lx", r);
                retry = now + 1000;
            }
        }
        if (mode == HOSTING && advert_new) {
            unsigned char data[200];
            unsigned int size;
            LightLock_Lock(&lock);
            size = advert_size;
            memcpy(data, advert, size);
            advert_new = 0;
            LightLock_Unlock(&lock);
            udsSetApplicationData(data, size);
        }
        if (mode == IDLE && want_guest != 0 && !kh_net_scanning && running && now >= retry) {
            const unsigned int ip = want_guest;
            int at = 0;
            while (at < ROOMS && found_ip[at] != ip) ++at;
            if (at < ROOMS) {
                const Result r = udsConnectNetwork(&found[at], "KHDays3DS", 10, &bound, UDS_BROADCAST_NETWORKNODEID, UDSCONTYPE_Client, CHANNEL, RECEIVE);
                if (R_SUCCEEDED(r)) {
                    mode = GUEST;
                    host = ip;
                    failed = 0;
                    kh_log("Funk: verbunden");
                } else {
                    kh_log("Funk: Verbinden: %08lx", r);
                    retry = now + 300;
                    if (++failed > 12) want_guest = 0, failed = 0;
                }
            } else {
                want_guest = 0;
            }
        }
        if (mode == IDLE && kh_net_scanning && running && now - scanned >= 700) {
            scan();
            scanned = osGetTime();
        }
        if (mode == IDLE && kh_net_scanning && now - told >= 120) {
            told = now;
            repeat(osGetTime());
            any = 1;
        }
        while ((p = take(&out)) != NULL) {
            if (mode == HOSTING && p->ip >> 16 == 0x0a01) send_node((u16)(p->ip & 0xffff), p->data, p->size);
            else if (mode == GUEST && p->ip == host) send_node(UDS_HOST_NETWORKNODEID, p->data, p->size);
            free(p);
        }
        if (mode != IDLE) any |= receive_all(mode, host);
        if (mode == GUEST && now - looked >= 500) { /* ist der Gastgeber weg, beendet das System die Verbindung */
            udsConnectionStatus s;
            looked = now;
            if (R_SUCCEEDED(udsGetConnectionStatus(&s)) && s.status != 3 && s.status != 9 && s.status != 10) {
                kh_log("Funk: Verbindung verloren (Zustand %lu, Grund %lu)", s.status, s.unk_x4);
                udsDisconnectNetwork();
                udsUnbind(&bound);
                forget_parts();
                if (want_guest == host) want_guest = 0;
                mode = IDLE;
                host = 0;
            }
        }
        if (any) LightEvent_Signal(&arrived);
        LightEvent_WaitTimeout(&wake, mode == IDLE ? 20000000 : 2500000);
    }
    if (mode == HOSTING) udsDestroyNetwork();
    if (mode == GUEST) udsDisconnectNetwork();
    if (mode != IDLE) udsUnbind(&bound);
    forget_parts();
}

/* --- net.h ------------------------------------------------------------------------------------------ */

int khdays_host_net_start(void)
{
    if (ready) return 1;
    LightLock_Init(&lock);
    LightEvent_Init(&wake, RESET_ONESHOT);
    LightEvent_Init(&arrived, RESET_ONESHOT);
    out.last = &out.first;
    in[0].last = &in[0].first;
    in[1].last = &in[1].first;
    ready = 1;
    return 1;
}

KhdaysUdp *khdays_host_udp_open(unsigned short port, int shared)
{
    (void)port;
    if (opened == 0) {
        s32 priority = 0x30;
        const Result r = udsInit(SHARED, NULL);
        if (R_FAILED(r)) {
            kh_log("Funk: kein Zugriff (%08lx); ist der Funk der Konsole an?", r);
            return NULL;
        }
        want_host = 0;
        want_guest = 0;
        advert_size = 0;
        memset(found_ip, 0, sizeof(found_ip));
        svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
        running = 1;
        worker = threadCreate(run, NULL, 0x8000, priority - 3, -2, false);
        if (worker == NULL) {
            udsExit();
            return NULL;
        }
        kh_log("Funk: bereit");
    }
    ++opened;
    return shared ? &lobby : &session;
}

unsigned short khdays_host_udp_port(const KhdaysUdp *udp) { (void)udp; return PORT; }
int khdays_host_udp_join(KhdaysUdp *udp, unsigned int group) { (void)udp; (void)group; return 1; }

int khdays_host_udp_send(KhdaysUdp *udp, const KhdaysNetAddress *to, const void *data, size_t size)
{
    const unsigned char *d = (const unsigned char *)data;
    (void)udp;
    if (size < 16) return 0;
    if (to->ip == GROUP) {
        if (d[4] == K_GONE) want_host = 0;
        if (d[4] == K_ANNOUNCE && size >= 36) {
            /* Kopf, die festen 20 Byte und die Angaben des Spiels; Name und Passwort eines PC-Raums bleiben weg */
            const unsigned int info = d[32] | (unsigned int)d[33] << 8, keep = 36 + info;
            unsigned char next[200];
            if (keep > sizeof(next) || keep > size) {
                kh_log("Funk: Ankuendigung zu gross (%u)", keep);
                return 0;
            }
            memcpy(next, d, keep);
            next[6] = (unsigned char)(keep - 16);
            next[7] = (unsigned char)((keep - 16) >> 8);
            LightLock_Lock(&lock);
            if (keep != advert_size || memcmp(next, advert, keep) != 0) {
                memcpy(advert, next, keep);
                advert_size = keep;
                advert_new = 1;
            }
            LightLock_Unlock(&lock);
            want_guest = 0;
            want_host = 1;
        }
        LightEvent_Signal(&wake);
        return 1;
    }
    if (to->ip >> 16 == 0x0a00 && d[4] == 3) want_guest = to->ip; /* JOIN */
    put(&out, to->ip, data, (unsigned int)size);
    if (to->ip >> 16 == 0x0a00 && d[4] == K_LEAVE) want_guest = 0;
    LightEvent_Signal(&wake);
    return 1;
}

long khdays_host_udp_receive(KhdaysUdp *udp, KhdaysNetAddress *from, void *data, size_t room)
{
    Packet *p = take(&in[udp->lobby]);
    long size;
    if (p == NULL) return -1;
    size = (long)(p->size < room ? p->size : room);
    memcpy(data, p->data, (size_t)size);
    from->ip = p->ip;
    from->port = PORT;
    free(p);
    return size;
}

void khdays_host_udp_wait(KhdaysUdp *const *udps, int count, int ms)
{
    (void)udps;
    (void)count;
    if (in[0].count == 0 && in[1].count == 0) LightEvent_WaitTimeout(&arrived, (s64)ms * 1000000);
}

void khdays_host_udp_close(KhdaysUdp *udp)
{
    if (udp == NULL || opened == 0 || --opened > 0) return;
    running = 0;
    LightEvent_Signal(&wake);
    threadJoin(worker, U64_MAX);
    threadFree(worker);
    worker = NULL;
    drain(&out);
    drain(&in[0]);
    drain(&in[1]);
    udsExit();
    kh_log("Funk: aus");
}

int khdays_host_net_addresses(unsigned int *ips, int room) { (void)ips; (void)room; return 0; }
int khdays_host_net_resolve(const char *text, unsigned short port, KhdaysNetAddress *to) { (void)text; (void)port; (void)to; return 0; }
unsigned int khdays_host_build_identity(void) { return 0x3DD50013u; } /* 19: Fassungen, die zusammen spielen koennen */

void khdays_host_random(void *data, size_t size)
{
    static u64 state;
    unsigned char *d = (unsigned char *)data;
    if (state == 0) {
        u64 friend_seed = 0;
        if (R_SUCCEEDED(cfguInit())) { /* zwei Konsolen, die im selben Augenblick starten, sollen sich unterscheiden */
            CFGU_GetConfigInfoBlk2(8, 0x00090001, &friend_seed);
            cfguExit();
        }
        state = svcGetSystemTick() ^ osGetTime() << 20 ^ friend_seed * 0x9E3779B97F4A7C15ull;
    }
    for (size_t i = 0; i < size; ++i) {
        state += 0x9E3779B97F4A7C15ull;
        u64 z = state;
        z = (z ^ z >> 30) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ z >> 27) * 0x94D049BB133111EBull;
        d[i] = (unsigned char)(z >> 56);
    }
}
