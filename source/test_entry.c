#include <string.h>
/* Testeinstieg: sdmc:/3ds/khdays/bilder/tag.txt "Tag [Mission Skript]" setzt beim ersten Spielfeld einer Sitzung den
 * Tag der Geschichte und auf Wunsch die Mission. Nach KHDAYS_TEST_DAY/_EVENT des PC-Ports (scene_trace.c). */
#include <3ds.h>
#include <stdio.h>
#include "kh3ds.h"

extern void GameState_SetField(unsigned int a, unsigned int b, unsigned int c);

void kh_field_record(void *record)
{
    static int done;
    u16 *r = record;
    kh_log("Spielfeld: Mission %u, Skript %u", r[1], r[2]);
    if (!done) {
        FILE *f = fopen("sdmc:/3ds/khdays/bilder/tag.txt", "r");
        int day, mission, script;
        const int n = f != NULL ? fscanf(f, "%d %d %d", &day, &mission, &script) : 0;
        done = 1;
        if (f != NULL) {
            fclose(f);
        }
        if (n >= 1) {
            GameState_SetField(0, 9, (unsigned)day);
        }
        if (n >= 3) {
            r[1] = (u16)mission;
            r[2] = (u16)script;
        }
        if (n >= 1) {
            kh_log("Testeinstieg: Tag %d, Mission %u, Skript %u", day, r[1], r[2]);
        }
    }
}

/* Test des Abspanns: gibt es sdmc:/3ds/khdays/bilder/abspann.txt, startet das Titelbild statt des Vorspanns dessen
 * Szene (Overlay 11) wie Ov000_LeaveTitleForScene und bleibt danach stehen. */
extern void *__real_Ov000_FadeOutAndStartMovie(void);
extern void Ov000_TeardownTitleScene(void);
extern void LoadOverlaySync(int arg, unsigned id);
extern void *InstantiateClass(void *class_desc, int arg);
extern int data_ov011_0205e8a0;
extern void *data_ov000_0205ac3c;
extern void *NNSi_FndGetCurrentRootHeap(void);

static void *stay(void) { return NULL; }

void *__wrap_Ov000_FadeOutAndStartMovie(void)
{
    static int no_test;
    FILE *f = no_test ? NULL : fopen("sdmc:/3ds/khdays/bilder/abspann.txt", "r");
    no_test = 1;
    if (f == NULL) {
        return __real_Ov000_FadeOutAndStartMovie();
    }
    fclose(f);
    kh_log("Test: Abspann");
    data_ov000_0205ac3c = NNSi_FndGetCurrentRootHeap();
    Ov000_TeardownTitleScene();
    LoadOverlaySync(0, 11);
    InstantiateClass(&data_ov011_0205e8a0, 1);
    return (void *)stay;
}

/* Test der Gegner: sdmc:/3ds/khdays/bilder/gegner.txt nennt Klassen (hexadezimal); die Gegnertabelle jeder Mission
 * nennt dann der Reihe nach diese. */
extern u32 kh_test_step;
extern struct { void *table; struct { u8 rows, groups, pad[2]; u8 *row; } *list; } *data_ov002_0207fa14;
extern int __real_Ov002_LoadObjectRecordsAndDrops(int a, int b, int c, int d);

int __wrap_Ov002_LoadObjectRecordsAndDrops(int a, int b, int c, int d)
{
    const int result = __real_Ov002_LoadObjectRecordsAndDrops(a, b, c, d);
    FILE *f = kh_test_step != 0 ? fopen("sdmc:/3ds/khdays/bilder/gegner.txt", "r") : NULL;
    unsigned list[8];
    int count = 0;
    while (f != NULL && count < 8 && fscanf(f, "%x", &list[count]) == 1) {
        ++count;
    }
    if (f != NULL) {
        fclose(f);
    }
    for (int i = 0; count > 0 && data_ov002_0207fa14->list != NULL && i < data_ov002_0207fa14->list->rows; ++i) {
        kh_log("Gegner der Klasse %02x statt %02x", list[i % count], data_ov002_0207fa14->list->row[16 * i]);
        data_ov002_0207fa14->list->row[16 * i] = (u8)list[i % count];
    }
    return result;
}

/* Test der Zwischenszenen: steht in sdmc:/3ds/khdays/bilder/szene.txt eine Nummer aus ev/EV_S.p2, spielt das erste
 * Ereignis diese Szene (nach KHDAYS_TEST_SCENE des PC-Ports). func_020200b4: Zahl aus Text ("4:196"). */
extern int __real_func_020200b4(const char *s);

int __wrap_func_020200b4(const char *s)
{
    static int scene = -2, next, archive = 4; /* szene.txt: "196" oder "1:45" */
    if (scene == -2 && (s[0] == '4' || s[0] == '5') && s[1] == ':') {
        FILE *f = kh_test_step != 0 ? fopen("sdmc:/3ds/khdays/bilder/szene.txt", "r") : NULL;
        scene = -1;
        if (f != NULL) {
            char text[24] = "";
            if (fgets(text, sizeof(text), f) == NULL || (sscanf(text, "%d:%d", &archive, &scene) != 2 && sscanf(text, "%d", &scene) != 1)) scene = -1;
            if (strchr(text, ':') == NULL) archive = 4, sscanf(text, "%d", &scene);
            fclose(f);
        }
    }
    if (scene >= 0 && next == 0 && (s[0] == '4' || s[0] == '5') && s[1] == ':') {
        next = 1;
        return archive;
    } else if (scene >= 0 && next == 1) {
        kh_log("Testszene: %d:%d statt %s", archive, scene, s);
        next = 2;
        return scene;
    }
    if (kh_test_step != 0 && s[0] != 0 && s[1] == ':') {
        kh_log("Szene %s", s);
    }
    return __real_func_020200b4(s);
}

/* Test des Kommandomenues: mit sdmc:/3ds/khdays/bilder/magie.txt hat Roxas vier Zauber und drei Items. */
typedef struct {
    u16 *keys;
    u16 count, pad;
    int cells;
} PanelSetup;
extern void *__real_Ov002_CreatePanelSession(PanelSetup *request);
extern u8 data_0204c714[];

static int test_magic;

void *__wrap_Ov002_CreatePanelSession(PanelSetup *request)
{
    static u16 items[3] = {2, 3, 5};
#ifdef KH_IMMORTAL
    FILE *f = fopen("sdmc:/3ds/khdays/bilder/magie.txt", "r");
#else
    FILE *f = kh_test_step != 0 ? fopen("sdmc:/3ds/khdays/bilder/magie.txt", "r") : NULL;
#endif
    void *step;
    if (f != NULL) {
        fclose(f);
        request->cells |= 0x2d;
        request->keys = items;
        request->count = 3;
    }
    step = __real_Ov002_CreatePanelSession(request);
    test_magic = f != NULL;
    return step;
}

void kh_test_magic(void *actor)
{
    if (test_magic && ((u8 *)actor)[9] == 0) {
        static u16 full; /* im Test bleibt Roxas am Leben */
        u16 *hp = (u16 *)((u8 *)actor + 0x12);
        if (*hp > full) full = *hp;
        *hp = full;
        u16 *mask = (u16 *)((u8 *)actor + 0x2288);
        mask[0] = mask[0] != 0 ? mask[0] : 1;
        *(u32 *)(mask + 4) |= 0x2d;
        for (int i = 0; i < 6; ++i) {
            if (data_0204c714[2 * i] == 0) data_0204c714[2 * i] = (u8)(i + 2);
        }
        if (test_magic == 1) {
            extern void Ov002_PanelSetEntryTag(unsigned short key, int count);
            test_magic = 2;
            Ov002_PanelSetEntryTag(2, 3);
            Ov002_PanelSetEntryTag(3, 1);
            Ov002_PanelSetEntryTag(5, 2);
        }
    }
}

/* Test des Ergebnisbildschirms: mit sdmc:/3ds/khdays/bilder/ergebnis.txt kommt er statt der ersten Szene nach dem Titel. */
extern void __real_Scene_RequestPending(int id, int arg);
void __wrap_Scene_RequestPending(int id, int arg)
{
    static int done;
    if (kh_test_step != 0) {
        FILE *f = done || id < 2 ? NULL : fopen("sdmc:/3ds/khdays/bilder/ergebnis.txt", "r");
        kh_log("Szenenwunsch %d (%d)", id, arg);
        if (f != NULL) {
            if (fscanf(f, "%d %d", &id, &arg) == 2) done = 1;
            fclose(f);
        }
    }
    __real_Scene_RequestPending(id, arg);
}

/* Test der Figuren: sdmc:/3ds/khdays/bilder/figur.txt nennt Paare (hexadezimal) "statt dieser die": 03 0F laesst in jeder
 * Szene mi/ch/0F.z auftreten, wo mi/ch/03.z gemeint war. */
extern int __real_FS_OpenFile(void *file, const char *path);
int __wrap_FS_OpenFile(void *file, const char *path);
int __wrap_FS_OpenFile(void *file, const char *path)
{
    static unsigned pairs[8][2];
    static int count = -1;
    if (kh_test_step != 0 && count < 0) {
        FILE *f = fopen("sdmc:/3ds/khdays/bilder/figur.txt", "r");
        count = 0;
        while (f != NULL && count < 8 && fscanf(f, "%x %x", &pairs[count][0], &pairs[count][1]) == 2) ++count;
        if (f != NULL) fclose(f);
    }
    for (int i = 0; i < count; ++i) {
        char want[16], *at;
        snprintf(want, sizeof(want), "mi/ch/%02X.z", pairs[i][0]);
        at = path != NULL ? strstr(path, want) : NULL;
        if (at != NULL) {
            char other[128];
            snprintf(other, sizeof(other), "%.*smi/ch/%02X.z", (int)(at - path), path, pairs[i][1]);
            kh_log("Test: %s statt %s", other, path);
            return __real_FS_OpenFile(file, other);
        }
    }
    return __real_FS_OpenFile(file, path);
}

/* Test voller Kaempfe (EXTRA=-DKH_CROWD_TEST=<n>): jeder Gegner der Mission wird n-mal angelegt. */
extern void __real_Ov002_CreateActorFromMarker(int source, int row);
void __wrap_Ov002_CreateActorFromMarker(int source, int row)
{
#ifdef KH_CROWD_TEST
    static int made;
    for (int i = 1; i < KH_CROWD_TEST; ++i) {
        ++made;
        __real_Ov002_CreateActorFromMarker(source, row);
    }
    kh_log("Test: %d Gegner mehr (Zeile %d)", made, row);
#endif
    __real_Ov002_CreateActorFromMarker(source, row);
}
