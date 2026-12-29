/* Kooperative Kontexte fuer die Threads des Spiels (host/app/context.h): alle laufen im selben 3DS-Thread. */
#include <3ds.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "../build/port/host/app/context.h"
#include "kh3ds.h"

#define STACK_SIZE 0x40000u

struct KhdaysContext {
    u32 sp;
    void *stack;
};
extern void kh_context_swap(u32 *save_sp, u32 load_sp);
extern void kh_context_first(void);

static KhdaysContext first;
static KhdaysContext *current;

void khdays_context_stack_source(void *(*allocate)(size_t), void (*release)(void *, size_t))
{
    (void)allocate;
    (void)release;
}
KhdaysContext *khdays_context_init(void) { return current = &first; }
KhdaysContext *khdays_context_current(void) { return current; }

KhdaysContext *khdays_context_create(void (*entry)(void *argument), void *argument)
{
    KhdaysContext *c = calloc(1, sizeof(*c));
    u32 *sp;
    if (c == NULL || (c->stack = memalign(8, STACK_SIZE)) == NULL) {
        free(c);
        return NULL;
    }
    sp = (u32 *)((u32)c->stack + STACK_SIZE) - 28; /* der Rahmen von kh_context_swap */
    memset(sp, 0, 28 * 4);
    sp[0] = __builtin_arm_get_fpscr();
    sp[3 + 16 + 0] = (u32)entry;    /* r4 */
    sp[3 + 16 + 1] = (u32)argument; /* r5 */
    sp[3 + 16 + 8] = (u32)kh_context_first;
    c->sp = (u32)sp;
    return c;
}

void khdays_context_switch(KhdaysContext *to)
{
    KhdaysContext *const from = current;
    if (to != from) {
        current = to;
        kh_context_swap(&from->sp, to->sp);
    }
}

void khdays_context_delete(KhdaysContext *c)
{
    if (c != NULL && c != &first) {
        free(c->stack);
        free(c);
    }
}
