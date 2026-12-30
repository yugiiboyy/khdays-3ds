#ifndef KH_STREAMS_H
#define KH_STREAMS_H
#include <3ds.h>
#include "../build/port/sound/channels.h"
int kh_streams_prepared(int player, int channels, const u8 *channel, u32 ring, u32 ring_bytes, const void *header, u32 file_at,
                        int in_memory, u32 top, u32 bottom, u32 start_sample, int mono);
const KhdaysSoundSource *kh_streams_source(void);
u32 kh_streams_late(void);
#endif
