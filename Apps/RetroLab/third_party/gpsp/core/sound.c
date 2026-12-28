/* gameplaySP
 *
 * Copyright (C) 2006 Exophase <exophase@gmail.com>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of
 * the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */


#include "common.h"
#if defined(GPSP_BENCHMARK)
#include "gpsp_benchmark_timing.h"
#endif

direct_sound_struct direct_sound_channel[2];
gbc_sound_struct gbc_sound_channel[4];

u32 sound_frequency = GBA_SOUND_FREQUENCY;
u32 sound_freq_bits = 16;
u32 sound_headroom_shift;

u32 sound_on;
/* Mix bus. Accumulates all six channels at full 16-bit output scale
 * (PSG full swing +/-8192 per channel, direct sound +/-32768 per channel;
 * worst-case |sum| = 4*8192 + 2*32768 = 98304, so s32 entries are required).
 * Historically this was an s16 buffer at 12-bit scale with a x16 shift at
 * readout, which quantized every channel to a 12-bit grid before mixing and
 * left the bottom 4 bits of the libretro output permanently zero. */
static s32 sound_buffer[BUFFER_SIZE];
static u32 sound_buffer_base;

static fixed16_16 gbc_sound_tick_step;

/* Queue 4 samples to the top of the DS FIFO, wrap around circularly */

void sound_timer_queue32(u32 channel, u32 value)
{
  direct_sound_struct *ds = &direct_sound_channel[channel];

  u32 top = ds->fifo_top;
  if (!(top & 3))
  {
    u32 word = eswap32(value);
    memcpy(__builtin_assume_aligned(ds->fifo + top, 4), &word, sizeof(word));
  }
  else
  {
    ds->fifo[top] = value;
    ds->fifo[(top + 1) & 31] = value >> 8;
    ds->fifo[(top + 2) & 31] = value >> 16;
    ds->fifo[(top + 3) & 31] = value >> 24;
  }
  ds->fifo_top = (top + 4) & 31;
}


GPSP_XTENSA_HOT u32 sound_timer_pops_to_event(u32 channel)
{
  const direct_sound_struct *ds = &direct_sound_channel[channel];
  if (dma[1].direct_sound_channel == channel ||
      dma[2].direct_sound_channel == channel)
  {
    /* sound_timer() starts the DMA once 16 or fewer samples are left. The
     * level wraps, so an empty FIFO only gets there after 16 pops. */
    u32 level = (ds->fifo_top - ds->fifo_base) % 32;
    return level > 16 ? level - 16 : (level ? 1 : 16);
  }
  /* Without DMA only CPU writes can feed an audible FIFO. */
  return (sound_on == 1 && ds->status != DIRECT_SOUND_INACTIVE) ? 1 : ~0U;
}

/* Pops samples off the base of the DS FIFO and mixes each into the ring for as
 * many output samples as it lasts, interpolating towards the next one. Starts a
 * DMA transfer to refill the FIFO whenever 16 or fewer samples are left. */
GPSP_XTENSA_HOT unsigned sound_timer(fixed8_24 frequency_step, u32 channel, u32 pops)
{
  int ret = 0;
  direct_sound_struct *ds = &direct_sound_channel[channel];
  const u32 status = sound_on == 1 ? ds->status : DIRECT_SOUND_INACTIVE;
  const u32 halve = ds->volume_halve;
  /* Factor the common x128 or x256 scale out of the interpolation. The
   * product then fits in 32 bits and uses the original rounding rule. */
  const u32 interp_shift = 8 + halve;
  const s32 interp_round = 128 << halve;
  const bool dma1 = dma[1].direct_sound_channel == channel;
  const bool dma2 = dma[2].direct_sound_channel == channel;
  fixed8_24 fifo_fractional = ds->fifo_fractional;
  u32 buffer_index = ds->buffer_index;
  u32 fifo_base = ds->fifo_base;
#if defined(GPSP_BENCHMARK_PHASE_WORK)
  u32 start_buffer_index = buffer_index;
#endif
#if defined(GPSP_BENCHMARK)
  gpsp_benchmark_timing_enter(GPSP_BENCHMARK_SOUND);
#endif

  while (pops--)
  {
    u32 fifo_next = (fifo_base + 1) & 31;

    if (status == DIRECT_SOUND_INACTIVE)
    {
      while (fifo_fractional <= 0xFFFFFF)
      {
        fifo_fractional += frequency_step;
        buffer_index = (buffer_index + 2) % BUFFER_SIZE;
      }
    }
    else if (fifo_fractional <= 0xFFFFFF)
    {
      s32 current = ds->fifo[fifo_base];
      s32 delta = ds->fifo[fifo_next] - current;
      s32 current_sample = (current * 256) >> halve;
      do
      {
        s32 dest_sample = current_sample +
          ((delta * (s32)(fifo_fractional >> 8) + interp_round) >> interp_shift);

        if (status & DIRECT_SOUND_LEFT)
          sound_buffer[buffer_index] += dest_sample;
        if (status & DIRECT_SOUND_RIGHT)
          sound_buffer[buffer_index + 1] += dest_sample;

        fifo_fractional += frequency_step;
        buffer_index = (buffer_index + 2) % BUFFER_SIZE;
      } while (fifo_fractional <= 0xFFFFFF);
    }
    fifo_fractional = fp8_24_fractional_part(fifo_fractional);
    fifo_base = fifo_next;

    if (((ds->fifo_top - fifo_base) % 32) <= 16)
    {
      if (dma1)
        dma_transfer(1, &ret);
      if (dma2)
        dma_transfer(2, &ret);
    }
  }

  ds->fifo_base = fifo_base;
  ds->buffer_index = buffer_index;
  ds->fifo_fractional = fifo_fractional;
#if defined(GPSP_BENCHMARK)
#if defined(GPSP_BENCHMARK_PHASE_WORK)
  gpsp_benchmark_timing_sound_direct(
   (buffer_index - start_buffer_index) & BUFFER_SIZE_MASK,
   status != DIRECT_SOUND_INACTIVE);
#endif
  gpsp_benchmark_timing_leave();
#endif
  return ret;
}

void sound_reset_fifo(u32 channel)
{
  memset(direct_sound_channel[channel].fifo, 0, 32);
}

// Initial pattern data = 4bits (signed)
// Channel volume = 12bits
// Envelope volume = 14bits
// Master volume = 2bits

// Recalculate left and right volume as volume changes.
// To calculate the current sample, use (sample * volume) >> 16

// Square waves range from -8 (low) to 7 (high)

const s8 square_pattern_duty[4][8] =
{
  { -8, -8, -8, -8,  7, -8, -8, -8 },
  { -8, -8, -8, -8,  7,  7, -8, -8 },
  { -8, -8,  7,  7,  7,  7, -8, -8 },
  {  7,  7,  7,  7, -8, -8,  7,  7 },
};

s8 wave_samples[64];

u32 noise_table15[1024];
u32 noise_table7[4];

const u32 gbc_sound_master_volume_table[4] = { 1, 2, 4, 0 };

const u32 gbc_sound_channel_volume_table[8] =
{
  fixed_div(0, 7, 12),
  fixed_div(1, 7, 12),
  fixed_div(2, 7, 12),
  fixed_div(3, 7, 12),
  fixed_div(4, 7, 12),
  fixed_div(5, 7, 12),
  fixed_div(6, 7, 12),
  fixed_div(7, 7, 12)
};

const u32 gbc_sound_envelope_volume_table[16] =
{
  fixed_div(0, 15, 14),
  fixed_div(1, 15, 14),
  fixed_div(2, 15, 14),
  fixed_div(3, 15, 14),
  fixed_div(4, 15, 14),
  fixed_div(5, 15, 14),
  fixed_div(6, 15, 14),
  fixed_div(7, 15, 14),
  fixed_div(8, 15, 14),
  fixed_div(9, 15, 14),
  fixed_div(10, 15, 14),
  fixed_div(11, 15, 14),
  fixed_div(12, 15, 14),
  fixed_div(13, 15, 14),
  fixed_div(14, 15, 14),
  fixed_div(15, 15, 14)
};

u32 gbc_sound_buffer_index = 0;
u32 gbc_sound_last_cpu_ticks = 0;
u32 gbc_sound_partial_ticks = 0;

u32 gbc_sound_master_volume_left;
u32 gbc_sound_master_volume_right;
u32 gbc_sound_master_volume;

#define update_volume_channel_envelope(channel)                               \
  volume_##channel = gbc_sound_envelope_volume_table[envelope_volume] *       \
   gbc_sound_channel_volume_table[gbc_sound_master_volume_##channel] *        \
   gbc_sound_master_volume_table[gbc_sound_master_volume]                     \

#define update_volume_channel_noenvelope(channel)                             \
  volume_##channel = gs->wave_volume *                                        \
   gbc_sound_channel_volume_table[gbc_sound_master_volume_##channel] *        \
   gbc_sound_master_volume_table[gbc_sound_master_volume]                     \

#define update_volume(type)                                                   \
  update_volume_channel_##type(left);                                         \
  update_volume_channel_##type(right)                                         \

#define update_tone_sweep()                                                   \
  if(gs->sweep_status)                                                        \
  {                                                                           \
    u32 sweep_ticks = gs->sweep_ticks - 1;                                    \
                                                                              \
    if(sweep_ticks == 0)                                                      \
    {                                                                         \
      u32 rate = gs->rate;                                                    \
                                                                              \
      if(gs->sweep_direction)                                                 \
        rate = rate - (rate >> gs->sweep_shift);                              \
      else                                                                    \
        rate = rate + (rate >> gs->sweep_shift);                              \
                                                                              \
      if(rate > 2047) {                                                       \
        rate = 2047;                                                          \
        gs->active_flag = 0;                                                  \
        break;                                                                \
      }                                                                       \
                                                                              \
      frequency_step = psg_tone_step(rate);                                   \
                                                                              \
      gs->frequency_step = frequency_step;                                    \
      gs->rate = rate;                                                        \
                                                                              \
      sweep_ticks = gs->sweep_initial_ticks;                                  \
    }                                                                         \
    gs->sweep_ticks = sweep_ticks;                                            \
  }                                                                           \

#define update_tone_nosweep()                                                 \

#define update_tone_envelope()                                                \
  if(gs->envelope_status)                                                     \
  {                                                                           \
    u32 envelope_ticks = gs->envelope_ticks - 1;                              \
    envelope_volume = gs->envelope_volume;                                    \
                                                                              \
    if(envelope_ticks == 0)                                                   \
    {                                                                         \
      if(gs->envelope_direction)                                              \
      {                                                                       \
        if(envelope_volume != 15)                                             \
          envelope_volume = gs->envelope_volume + 1;                          \
      }                                                                       \
      else                                                                    \
      {                                                                       \
        if(envelope_volume != 0)                                              \
          envelope_volume = gs->envelope_volume - 1;                          \
      }                                                                       \
                                                                              \
      update_volume(envelope);                                                \
                                                                              \
      gs->envelope_volume = envelope_volume;                                  \
      gs->envelope_ticks = gs->envelope_initial_ticks;                        \
    }                                                                         \
    else                                                                      \
      gs->envelope_ticks = envelope_ticks;                                    \
  }                                                                           \

#define update_tone_noenvelope()                                              \

#define update_tone_counters(envelope_op, sweep_op)                           \
  tick_counter += gbc_sound_tick_step;                                        \
  if(tick_counter > 0xFFFF)                                                   \
  {                                                                           \
    if(gs->length_status)                                                     \
    {                                                                         \
      u32 length_ticks = gs->length_ticks - 1;                                \
      gs->length_ticks = length_ticks;                                        \
                                                                              \
      if(length_ticks == 0)                                                   \
      {                                                                       \
        gs->active_flag = 0;                                                  \
        break;                                                                \
      }                                                                       \
    }                                                                         \
                                                                              \
    update_tone_##envelope_op();                                              \
    update_tone_##sweep_op();                                                 \
                                                                              \
    tick_counter &= 0xFFFF;                                                   \
  }                                                                           \

/* Volume product carries 22 fractional bits below the old 12-bit grid;
 * keep 4 of them by accumulating at 16-bit scale, rounding to nearest.
 * Overflow-safe in s32: the product spans [-2^31, 7 * 2^28] and adding the
 * half-LSB 2^17 cannot exceed INT32_MAX nor underflow INT32_MIN. */
#define gbc_sound_render_sample_right()                                       \
  sound_buffer[buffer_index + 1] +=                                           \
   (current_sample * volume_right + (1 << 17)) >> 18                          \

#define gbc_sound_render_sample_left()                                        \
  sound_buffer[buffer_index] +=                                               \
   (current_sample * volume_left + (1 << 17)) >> 18                           \

#define gbc_sound_render_sample_both()                                        \
  gbc_sound_render_sample_right();                                            \
  gbc_sound_render_sample_left()                                              \

#define gbc_sound_render_samples(type, sample_length, envelope_op, sweep_op)  \
  for(i = 0; i < buffer_ticks; i++)                                           \
  {                                                                           \
    current_sample =                                                          \
     sample_data[fp16_16_to_u32(sample_index) % sample_length];               \
    gbc_sound_render_sample_##type();                                         \
                                                                              \
    sample_index += frequency_step;                                           \
    buffer_index = (buffer_index + 2) % BUFFER_SIZE;                          \
                                                                              \
    update_tone_counters(envelope_op, sweep_op);                              \
  }                                                                           \

#define get_noise_sample_full()                                               \
  current_sample =                                                            \
   ((s32)(noise_table15[fp16_16_to_u32(sample_index) >> 5] <<                 \
   (fp16_16_to_u32(sample_index) & 0x1F)) >> 31) ^ 0x07                       \

#define get_noise_sample_half()                                               \
  current_sample =                                                            \
   ((s32)(noise_table7[fp16_16_to_u32(sample_index) >> 5] <<                  \
   (fp16_16_to_u32(sample_index) & 0x1F)) >> 31) ^ 0x07                       \

#define gbc_sound_render_noise(type, noise_type, envelope_op, sweep_op)       \
  for(i = 0; i < buffer_ticks; i++)                                           \
  {                                                                           \
    get_noise_sample_##noise_type();                                          \
    gbc_sound_render_sample_##type();                                         \
                                                                              \
    sample_index += frequency_step;                                           \
                                                                              \
    if(sample_index >= u32_to_fp16_16(gbc_noise_wrap_##noise_type))           \
      sample_index -= u32_to_fp16_16(gbc_noise_wrap_##noise_type);            \
                                                                              \
    buffer_index = (buffer_index + 2) % BUFFER_SIZE;                          \
    update_tone_counters(envelope_op, sweep_op);                              \
  }                                                                           \

#define gbc_sound_render_channel(type, sample_length, envelope_op, sweep_op)  \
  buffer_index = gbc_sound_buffer_index;                                      \
  sample_index = gs->sample_index;                                            \
  frequency_step = gs->frequency_step;                                        \
  tick_counter = gs->tick_counter;                                            \
                                                                              \
  update_volume(envelope_op);                                                 \
                                                                              \
  switch(gs->status)                                                          \
  {                                                                           \
    case GBC_SOUND_INACTIVE:                                                  \
      break;                                                                  \
                                                                              \
    case GBC_SOUND_LEFT:                                                      \
      gbc_sound_render_##type(left, sample_length, envelope_op, sweep_op);    \
      break;                                                                  \
                                                                              \
    case GBC_SOUND_RIGHT:                                                     \
      gbc_sound_render_##type(right, sample_length, envelope_op, sweep_op);   \
      break;                                                                  \
                                                                              \
    case GBC_SOUND_LEFTRIGHT:                                                 \
      gbc_sound_render_##type(both, sample_length, envelope_op, sweep_op);    \
      break;                                                                  \
  }                                                                           \
                                                                              \
  gs->sample_index = sample_index;                                            \
  gs->tick_counter = tick_counter;                                            \

void render_gbc_sound()
{
  u32 i, i2;
  gbc_sound_struct *gs = gbc_sound_channel;
  fixed16_16 sample_index, frequency_step;
  fixed16_16 tick_counter;
  u32 buffer_index;
  s32 volume_left, volume_right;
  u32 envelope_volume;
  s32 current_sample;
  u16 sound_status = read_ioreg(REG_SOUNDCNT_X) & 0xFFF0;
  const s8 *sample_data;
  u32 tick_delta = cpu_ticks - gbc_sound_last_cpu_ticks;
#if defined(GPSP_BENCHMARK)
  gpsp_benchmark_timing_enter(GPSP_BENCHMARK_SOUND);
#endif
  /* Convert CPU ticks to 16.16 samples. At the normal 2^24 Hz clock,
   * all supported sample rates are divisible by 256. */
#ifdef OVERCLOCK_60FPS
  fixed16_16 buffer_ticks = (fixed16_16)
   ((((u64)tick_delta * sound_frequency) << 16) / GBC_BASE_RATE_INT);
#else
  fixed16_16 buffer_ticks = tick_delta * (sound_frequency >> 8);
#endif
  if (!tick_delta)
  {
#if defined(GPSP_BENCHMARK)
#if defined(GPSP_BENCHMARK_PHASE_WORK)
    gpsp_benchmark_timing_sound_psg(0);
#endif
    gpsp_benchmark_timing_leave();
#endif
    return;
  }

  gbc_update_count++;
  gbc_sound_partial_ticks += fp16_16_fractional_part(buffer_ticks);
  buffer_ticks = fp16_16_to_u32(buffer_ticks);

  if(gbc_sound_partial_ticks > 0xFFFF)
  {
    buffer_ticks += 1;
    gbc_sound_partial_ticks &= 0xFFFF;
  }

  if(sound_on == 1)
  {
    s8 *wave_bank;
    gs = gbc_sound_channel + 0;
    if(gs->active_flag)
    {
      sound_status |= 0x01;
      sample_data = &square_pattern_duty[gs->sample_table_idx][0];
      envelope_volume = gs->envelope_volume;
      gbc_sound_render_channel(samples, 8, envelope, sweep);
    }

    gs = gbc_sound_channel + 1;
    if(gs->active_flag)
    {
      sound_status |= 0x02;
      sample_data = &square_pattern_duty[gs->sample_table_idx][0];
      envelope_volume = gs->envelope_volume;
      gbc_sound_render_channel(samples, 8, envelope, nosweep);
    }

    gs = gbc_sound_channel + 2;
    if(gbc_sound_wave_update)
    {
       unsigned bank = (gs->wave_bank == 1) ? 1 : 0;
       u8 *wave_ram = ((u8 *)io_registers) + 0x90;

       wave_bank = wave_samples + (bank * 32);
       for(i = 0, i2 = 0; i < 16; i++, i2 += 2)
       {
          current_sample = wave_ram[i];
          wave_bank[i2] = (((current_sample >> 4) & 0x0F) - 8);
          wave_bank[i2 + 1] = ((current_sample & 0x0F) - 8);
       }

       gbc_sound_wave_update = 0;
    }

    if((gs->active_flag) && (gs->master_enable))
    {
      sound_status |= 0x04;
      sample_data = wave_samples;
      if(gs->wave_type == 0)
      {
        if(gs->wave_bank == 1)
          sample_data += 32;

        gbc_sound_render_channel(samples, 32, noenvelope, nosweep);
      }
      else
      {
        gbc_sound_render_channel(samples, 64, noenvelope, nosweep);
      }
    }

    gs = gbc_sound_channel + 3;
    if(gs->active_flag)
    {
      sound_status |= 0x08;
      envelope_volume = gs->envelope_volume;

      if(gs->noise_type == 1)
      {
        gbc_sound_render_channel(noise, half, envelope, nosweep);
      }
      else
      {
        gbc_sound_render_channel(noise, full, envelope, nosweep);
      }
    }
  }

  write_ioreg(REG_SOUNDCNT_X, sound_status);

  gbc_sound_last_cpu_ticks = cpu_ticks;
  gbc_sound_buffer_index =
   (gbc_sound_buffer_index + (buffer_ticks * 2)) % BUFFER_SIZE;
#if defined(GPSP_BENCHMARK)
#if defined(GPSP_BENCHMARK_PHASE_WORK)
  gpsp_benchmark_timing_sound_psg(buffer_ticks);
#endif
  gpsp_benchmark_timing_leave();
#endif
}

// Special thanks to blarrg for the LSFR frequency used in Meridian, as posted
// on the forum at http://meridian.overclocked.org:
// http://meridian.overclocked.org/cgi-bin/wwwthreads/showpost.pl?Board=merid
// angeneraldiscussion&Number=2069&page=0&view=expanded&mode=threaded&sb=4
// Hope you don't mind me borrowing it ^_-

static void init_noise_table(u32 *table, u32 period, u32 bit_length)
{
  u32 shift_register = 0xFF;
  u32 mask = ~(1 << bit_length);
  s32 table_pos, bit_pos;
  u32 current_entry;
  u32 table_period = (period + 31) / 32;

  // Bits are stored in reverse order so they can be more easily moved to
  // bit 31, for sign extended shift down.

  for(table_pos = 0; table_pos < table_period; table_pos++)
  {
    current_entry = 0;
    for(bit_pos = 31; bit_pos >= 0; bit_pos--)
    {
      current_entry |= (shift_register & 0x01) << bit_pos;

      shift_register =
       ((1 & (shift_register ^ (shift_register >> 1))) << bit_length) |
       ((shift_register >> 1) & mask);
    }

    table[table_pos] = current_entry;
  }
}

void reset_sound(void)
{
  direct_sound_struct *ds = direct_sound_channel;
  gbc_sound_struct *gs = gbc_sound_channel;
  u32 i;

  sound_on = 0;
  sound_buffer_base = 0;
  memset(sound_buffer, 0, sizeof(sound_buffer));

  for(i = 0; i < 2; i++, ds++)
  {
    ds->buffer_index = 0;
    ds->status = DIRECT_SOUND_INACTIVE;
    ds->fifo_top = 0;
    ds->fifo_base = 0;
    ds->fifo_fractional = 0;
    ds->volume_halve = 1;
    memset(ds->fifo, 0, 32);
  }

  gbc_sound_buffer_index = 0;
  gbc_sound_last_cpu_ticks = 0;
  gbc_sound_partial_ticks = 0;

  gbc_sound_master_volume_left = 0;
  gbc_sound_master_volume_right = 0;
  gbc_sound_master_volume = 0;
  memset(wave_samples, 0, 64);

  memset(&gbc_sound_channel[0], 0, sizeof(gbc_sound_channel));
  for(i = 0; i < 4; i++, gs++)
  {
    gs->status = GBC_SOUND_INACTIVE;
    gs->sample_table_idx = 2;
    gs->active_flag = 0;
  }
}

/* PSG length, envelope and sweep run at 256 Hz: 256 / sound_frequency in
 * 16.16, i.e. 256 at 65536 Hz and 512 at 32768 Hz. */
void sound_update_tick_step(void)
{
  gbc_sound_tick_step = (fixed16_16)(1u << (24 - sound_freq_bits));
}

void init_sound()
{
  sound_update_tick_step();

  init_noise_table(noise_table15, 32767, 14);
  init_noise_table(noise_table7, 127, 6);

  reset_sound();
}


bool sound_check_savestate(const u8 *src)
{
  static const char *gvars[] = {
    "on", "buf-base", "gbc-buf-idx", "gbc-last-cpu-ticks",
    "gbc-partial-ticks", "gbc-ms-vol-left", "gbc-ms-vol-right", "gbc-ms-vol"
  };
  static const char *dsvars[] = {
    "status", "volume", "fifo-base", "fifo-top", "fifo-frac", "buf-idx"
  };
  static const char *gsvars[] = {
    "status", "rate", "freq-step", "sample-idx", "tick-cnt", "volume",
    "active", "enable", "env-vol0", "env-vol", "env-dir", "env-status",
    "env-ticks0", "env-ticks", "sweep-status", "sweep-dir", "sweep-ticks0",
    "sweep-ticks","sweep-shift", "wav-type", "wav-bank", "wav-vol",
    "len-status", "len-ticks", "noise-type", "sample-tbl"
  };

  int i;
  if (!bson_contains_doc(src, "sound"))
    return false;
  const u8 *snddoc = bson_find_key(src, "sound");

  for (i = 0; i < sizeof(gvars)/sizeof(gvars[0]); i++)
    if (!bson_contains_key(snddoc, gvars[i], BSON_TYPE_INT32))
      return false;
  if (!bson_contains_bytes(snddoc, "wav-samples", sizeof(wave_samples)))
    return false;

  /* Values used as indexes or shift counts are checked here, before any
     state is replaced: the mix ring (stereo pairs) and volume tables. */
  {
    u32 base, idx, left, right, master;
    bson_read_int32(snddoc, "buf-base", &base);
    bson_read_int32(snddoc, "gbc-buf-idx", &idx);
    bson_read_int32(snddoc, "gbc-ms-vol-left", &left);
    bson_read_int32(snddoc, "gbc-ms-vol-right", &right);
    bson_read_int32(snddoc, "gbc-ms-vol", &master);
    if (base >= BUFFER_SIZE || idx >= BUFFER_SIZE || (idx & 1) ||
        left >= 8 || right >= 8 || master >= 4)
      return false;
  }


  for (i = 0; i < 2; i++)
  {
    char tn[4] = {'d', 's', '0' + i, 0};
    if (!bson_contains_doc(snddoc, tn))
      return false;
    const u8 *sndchan = bson_find_key(snddoc, tn);

    /* Own index: reusing i ended the channel loop after the first. */
    for (int j = 0; j < sizeof(dsvars)/sizeof(dsvars[0]); j++)
      if (!bson_contains_key(sndchan, dsvars[j], BSON_TYPE_INT32))
        return false;

    if (!bson_contains_bytes(sndchan, "fifo-bytes",
          sizeof(direct_sound_channel[0].fifo)))
      return false;

    /* FIFO positions, the volume shift and the mix ring index. */
    u32 fbase, ftop, vol, idx;
    bson_read_int32(sndchan, "fifo-base", &fbase);
    bson_read_int32(sndchan, "fifo-top", &ftop);
    bson_read_int32(sndchan, "volume", &vol);
    bson_read_int32(sndchan, "buf-idx", &idx);
    if (fbase >= 32 || ftop >= 32 || vol > 1 || idx >= BUFFER_SIZE ||
        (idx & 1))
      return false;
  }

  for (i = 0; i < 4; i++)
  {
    char tn[4] = {'g', 's', '0' + i, 0};
    if (!bson_contains_doc(snddoc, tn))
      return false;
    const u8 *sndchan = bson_find_key(snddoc, tn);

    for (int j = 0; j < sizeof(gsvars)/sizeof(gsvars[0]); j++)
      if (!bson_contains_key(sndchan, gsvars[j], BSON_TYPE_INT32))
        return false;

    /* Duty and envelope tables, the sweep shift (3 bits) and the rate
       (11 bits; steps divide by 2048 - rate). */
    u32 table, env, shift, rate;
    bson_read_int32(sndchan, "sample-tbl", &table);
    bson_read_int32(sndchan, "env-vol", &env);
    bson_read_int32(sndchan, "sweep-shift", &shift);
    bson_read_int32(sndchan, "rate", &rate);
    if (table >= 4 || env >= 16 || shift > 7 || rate >= 2048)
      return false;
  }

  return true;
}


bool sound_read_savestate(const u8 *src)
{
  int i;
  const u8 *snddoc = bson_find_key(src, "sound");

  /* The 256KiB ring buffer holding rendered samples is intentionally not
   * serialized (it would inflate the savestate well beyond its hard size
   * cap). Zero it on load so that the gbc_sound and direct_sound mixers,
   * which use += into this buffer, do not pick up stale data from before
   * the load. The saved buffer_base / buffer_index pair remains valid
   * against this zero-filled ring: any range that was 'in flight' at save
   * time decodes as silence after load instead of random pre-load mix.
   * This makes audio output deterministic across save/load at the cost of
   * up to one frame of silence at the load point. */
  memset(sound_buffer, 0, sizeof(sound_buffer));

  if (!(
    bson_read_int32(snddoc, "on", &sound_on) &&
    bson_read_int32(snddoc, "buf-base", &sound_buffer_base) &&
    bson_read_int32(snddoc, "gbc-buf-idx", &gbc_sound_buffer_index) &&
    bson_read_int32(snddoc, "gbc-last-cpu-ticks", &gbc_sound_last_cpu_ticks) &&
    bson_read_int32(snddoc, "gbc-partial-ticks", &gbc_sound_partial_ticks) &&
    bson_read_int32(snddoc, "gbc-ms-vol-left", &gbc_sound_master_volume_left) &&
    bson_read_int32(snddoc, "gbc-ms-vol-right", &gbc_sound_master_volume_right) &&
    bson_read_int32(snddoc, "gbc-ms-vol", &gbc_sound_master_volume) &&
    bson_read_bytes(snddoc, "wav-samples", wave_samples, sizeof(wave_samples))))
    return false;
  for (i = 0; i < 2; i++)
  {
    direct_sound_struct *ds = &direct_sound_channel[i];
    char tn[4] = {'d', 's', '0' + i, 0};
    const u8 *sndchan = bson_find_key(snddoc, tn);
    if (!(
      bson_read_int32(sndchan, "status", &ds->status) &&
      bson_read_int32(sndchan, "volume", &ds->volume_halve) &&
      bson_read_int32(sndchan, "fifo-base", &ds->fifo_base) &&
      bson_read_int32(sndchan, "fifo-top", &ds->fifo_top) &&
      bson_read_int32(sndchan, "fifo-frac", &ds->fifo_fractional) &&
      bson_read_bytes(sndchan, "fifo-bytes", ds->fifo, sizeof(ds->fifo)) &&
      bson_read_int32(sndchan, "buf-idx", &ds->buffer_index)))
      return false;
  }

  for (i = 0; i < 4; i++)
  {
    gbc_sound_struct *gs = &gbc_sound_channel[i];
    char tn[4] = {'g', 's', '0' + i, 0};
    const u8 *sndchan = bson_find_key(snddoc, tn);
    if (!(
      bson_read_int32(sndchan, "status", &gs->status) &&
      bson_read_int32(sndchan, "rate", &gs->rate) &&
      bson_read_int32(sndchan, "freq-step", &gs->frequency_step) &&
      bson_read_int32(sndchan, "sample-idx", &gs->sample_index) &&
      bson_read_int32(sndchan, "tick-cnt", &gs->tick_counter) &&
      bson_read_int32(sndchan, "volume", &gs->total_volume) &&
      bson_read_int32(sndchan, "active", &gs->active_flag) &&
      bson_read_int32(sndchan, "enable", &gs->master_enable) &&

      bson_read_int32(sndchan, "env-vol0", &gs->envelope_initial_volume) &&
      bson_read_int32(sndchan, "env-vol", &gs->envelope_volume) &&
      bson_read_int32(sndchan, "env-dir", &gs->envelope_direction) &&
      bson_read_int32(sndchan, "env-status", &gs->envelope_status) &&
      bson_read_int32(sndchan, "env-ticks0", &gs->envelope_initial_ticks) &&
      bson_read_int32(sndchan, "env-ticks", &gs->envelope_ticks) &&
      bson_read_int32(sndchan, "sweep-status", &gs->sweep_status) &&
      bson_read_int32(sndchan, "sweep-dir", &gs->sweep_direction) &&
      bson_read_int32(sndchan, "sweep-ticks0", &gs->sweep_initial_ticks) &&
      bson_read_int32(sndchan, "sweep-ticks", &gs->sweep_ticks) &&
      bson_read_int32(sndchan, "sweep-shift", &gs->sweep_shift) &&
      bson_read_int32(sndchan, "wav-type", &gs->wave_type) &&
      bson_read_int32(sndchan, "wav-bank", &gs->wave_bank) &&
      bson_read_int32(sndchan, "wav-vol", &gs->wave_volume) &&

      bson_read_int32(sndchan, "len-status", &gs->length_status) &&
      bson_read_int32(sndchan, "len-ticks", &gs->length_ticks) &&
      bson_read_int32(sndchan, "noise-type", &gs->noise_type) &&
      bson_read_int32(sndchan, "sample-tbl", &gs->sample_table_idx)))
      return false;
    /* The noise position indexes the table of the current width. A
       stopped channel may keep a 15-bit position after a switch to 7 bits
       (a retrigger clears it): wrap it instead of failing the load. */
    if (i == 3)
    {
      fixed16_16 wrap = u32_to_fp16_16(gs->noise_type == 1 ?
            gbc_noise_wrap_half : gbc_noise_wrap_full);
      gs->sample_index %= wrap;
    }
  }

  /* Older builds used a 64K-entry ring; keep restored indices inside this
     build's ring (the ring itself was just zero-filled above). */
  sound_buffer_base &= BUFFER_SIZE_MASK;
  gbc_sound_buffer_index &= BUFFER_SIZE_MASK;
  for (i = 0; i < 2; i++)
    direct_sound_channel[i].buffer_index &= BUFFER_SIZE_MASK;

  return true;
}

unsigned sound_write_savestate(u8 *dst)
{
  int i;
  u8 *wbptr, *startp = dst;
  bson_start_document(dst, "sound", wbptr);
  bson_write_int32(dst, "on", sound_on);
  bson_write_int32(dst, "buf-base", sound_buffer_base);
  bson_write_int32(dst, "gbc-buf-idx", gbc_sound_buffer_index);
  bson_write_int32(dst, "gbc-last-cpu-ticks", gbc_sound_last_cpu_ticks);
  bson_write_int32(dst, "gbc-partial-ticks", gbc_sound_partial_ticks);
  bson_write_int32(dst, "gbc-ms-vol-left", gbc_sound_master_volume_left);
  bson_write_int32(dst, "gbc-ms-vol-right", gbc_sound_master_volume_right);
  bson_write_int32(dst, "gbc-ms-vol", gbc_sound_master_volume);
  bson_write_bytes(dst, "wav-samples", wave_samples, sizeof(wave_samples));

  for (i = 0; i < 2; i++)
  {
    u8 *wbptr2;
    char tn[4] = {'d', 's', '0' + i, 0};
    bson_start_document(dst, tn, wbptr2);
    bson_write_int32(dst, "status", direct_sound_channel[i].status);
    bson_write_int32(dst, "volume", direct_sound_channel[i].volume_halve);
    bson_write_int32(dst, "fifo-base", direct_sound_channel[i].fifo_base);
    bson_write_int32(dst, "fifo-top", direct_sound_channel[i].fifo_top);
    bson_write_int32(dst, "fifo-frac", direct_sound_channel[i].fifo_fractional);
    bson_write_bytes(dst, "fifo-bytes", direct_sound_channel[i].fifo,
                          sizeof(direct_sound_channel[i].fifo));
    bson_write_int32(dst, "buf-idx", direct_sound_channel[i].buffer_index);
    bson_finish_document(dst, wbptr2);
  }

  for (i = 0; i < 4; i++)
  {
    gbc_sound_struct *gs = &gbc_sound_channel[i];
    u8 *wbptr2;
    char tn[4] = {'g', 's', '0' + i, 0};
    bson_start_document(dst, tn, wbptr2);
    bson_write_int32(dst, "status", gs->status);
    bson_write_int32(dst, "rate", gs->rate);
    bson_write_int32(dst, "freq-step", gs->frequency_step);
    bson_write_int32(dst, "sample-idx", gs->sample_index);
    bson_write_int32(dst, "tick-cnt", gs->tick_counter);
    bson_write_int32(dst, "volume", gs->total_volume);
    bson_write_int32(dst, "active", gs->active_flag);
    bson_write_int32(dst, "enable", gs->master_enable);

    bson_write_int32(dst, "env-vol0", gs->envelope_initial_volume);
    bson_write_int32(dst, "env-vol", gs->envelope_volume);
    bson_write_int32(dst, "env-dir", gs->envelope_direction);
    bson_write_int32(dst, "env-status", gs->envelope_status);
    bson_write_int32(dst, "env-ticks0", gs->envelope_initial_ticks);
    bson_write_int32(dst, "env-ticks", gs->envelope_ticks);
    bson_write_int32(dst, "sweep-status", gs->sweep_status);
    bson_write_int32(dst, "sweep-dir", gs->sweep_direction);
    bson_write_int32(dst, "sweep-ticks0", gs->sweep_initial_ticks);
    bson_write_int32(dst, "sweep-ticks", gs->sweep_ticks);
    bson_write_int32(dst, "sweep-shift", gs->sweep_shift);
    bson_write_int32(dst, "wav-type", gs->wave_type);
    bson_write_int32(dst, "wav-bank", gs->wave_bank);
    bson_write_int32(dst, "wav-vol", gs->wave_volume);

    bson_write_int32(dst, "len-status", gs->length_status);
    bson_write_int32(dst, "len-ticks", gs->length_ticks);
    bson_write_int32(dst, "noise-type", gs->noise_type);
    bson_write_int32(dst, "sample-tbl", gs->sample_table_idx);

    // No longer used fields, keep for backwards compatibility.
    bson_write_int32(dst, "env-step", 0);
    bson_finish_document(dst, wbptr2);
  }

  bson_finish_document(dst, wbptr);
  return (unsigned int)(dst - startp);
}

static inline void sound_read_span(s16 *out, s32 *source, u32 count, u32 shift)
{
   for (u32 i = 0; i < count; i++)
   {
      s32 sample = source[i] >> shift;
      source[i] = 0;
      out[i] = MIN(32767, MAX(-32768, sample));
   }
}

u32 sound_read_samples(s16 *out, u32 frames)
{
   u32 samples_to_read   = frames << 1;
   /* Get total number of samples in the buffer */
   u32 samples_available = (gbc_sound_buffer_index - sound_buffer_base) & BUFFER_SIZE_MASK;
   /* The last 512 samples are 'in use', and cannot
    * be read out yet */
   samples_available     = (samples_available > 512) ? (samples_available - 512) : 0;
   /* Available sample count must be an even number */
   samples_available     = (samples_available >> 1) << 1;

   if (samples_to_read > samples_available)
      samples_to_read = samples_available;

   u32 contiguous = MIN(samples_to_read, BUFFER_SIZE - sound_buffer_base);
   sound_read_span(out, sound_buffer + sound_buffer_base, contiguous, sound_headroom_shift);
   if (contiguous < samples_to_read)
      sound_read_span(out + contiguous, sound_buffer, samples_to_read - contiguous, sound_headroom_shift);

   sound_buffer_base += samples_to_read;
   sound_buffer_base &= BUFFER_SIZE_MASK;

   /* Function returns number of frames read */
   return (samples_to_read >> 1);
}

/* Discard everything queued in the ring and realign all producers and the
 * consumer. Called on an output-rate change: pending samples were rendered
 * at the old rate. Costs up to the 512-sample readout holdback of silence
 * while the ring refills; deterministic. */
void sound_flush_ring(void)
{
   memset(sound_buffer, 0, sizeof(sound_buffer));
   sound_buffer_base = gbc_sound_buffer_index;
   direct_sound_channel[0].buffer_index = gbc_sound_buffer_index;
   direct_sound_channel[1].buffer_index = gbc_sound_buffer_index;
}
