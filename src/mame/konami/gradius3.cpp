// license:BSD-3-Clause
// copyright-holders:Nicola Salmoria
/***************************************************************************

    Gradius 3 (GX945) (c) 1989 Konami

    driver by Nicola Salmoria

    This board uses the well known 052109 051962 custom gfx chips, however unlike
    all other games they fetch gfx data from RAM. The gfx ROMs are memory mapped
    on cpu B and the needed parts are copied to RAM at run time.

    There's also something wrong in the way tile banks are implemented in
    konami/k052109.cpp. They don't seem to be used by this game.

***************************************************************************/

#include "emu.h"

#include <cstdlib>
#include <cstdio>
#include <unordered_map>
#include <cstring>

#include "k051960.h"
#include "k052109.h"
#include "konamipt.h"
#include "konami_helper.h"

#include "cpu/m68000/m68000.h"
#include "cpu/z80/z80.h"
#include "machine/gen_latch.h"
#include "machine/timer.h"
#include "machine/watchdog.h"
#include "sound/k007232.h"
#include "sound/ymopm.h"

#include "emupal.h"
#include "speaker.h"


#define LOG_GFX (1 << 1)
#define LOG_IRQ (1 << 2)
#define LOG_UNKNOWN (1 << 3)

#define VERBOSE (0)
#include "logmacro.h"


namespace {

class gradius3_state : public driver_device
{
public:
	gradius3_state(const machine_config &mconfig, device_type type, const char *tag) :
		driver_device(mconfig, type, tag),
		m_gfxram(*this, "k052109"),
		m_sharedram(*this, "sharedram"),
		m_gfxrom(*this, "k051960"),
		m_maincpu(*this, "maincpu"),
		m_audiocpu(*this, "audiocpu"),
		m_subcpu(*this, "sub"),
		m_k007232(*this, "k007232"),
		m_k052109(*this, "k052109"),
		m_k051960(*this, "k051960"),
		m_screen(*this, "screen"),
		m_eat_timer(*this, "eattimer"),
		m_sub_eat_timer(*this, "subeattimer")
	{ }

	void gradius3(machine_config &config);

protected:
	virtual void device_post_load() override ATTR_COLD;
	virtual void machine_start() override ATTR_COLD;
	virtual void machine_reset() override ATTR_COLD;

private:
	/* memory pointers */
	required_shared_ptr<uint16_t> m_gfxram;
	required_shared_ptr<uint16_t> m_sharedram;
	required_region_ptr<uint8_t> m_gfxrom;

	/* misc */
	int32_t     m_priority = 0;
	int32_t     m_irqAen = 0;
	int32_t     m_ctrlA = 0;
	int32_t     m_irqBmask = 0;

	/* devices */
	required_device<cpu_device> m_maincpu;
	required_device<cpu_device> m_audiocpu;
	required_device<cpu_device> m_subcpu;
	required_device<k007232_device> m_k007232;
	required_device<k052109_device> m_k052109;
	required_device<k051960_device> m_k051960;
	required_device<screen_device> m_screen;

	uint16_t k052109_halfword_r(offs_t offset);
	void k052109_halfword_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	uint16_t k052109_main_r(offs_t offset);
	void k052109_main_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	uint16_t k052109_sub_r(offs_t offset);
	void k052109_sub_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	void gfxram_main_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	void gfxram_sub_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	uint16_t shared_main_r(offs_t offset);
	void shared_main_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	uint16_t shared_sub_r(offs_t offset);
	void shared_sub_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	void shared_trace(const char *who, bool is_write, offs_t offset, uint16_t data);
	uint8_t k051937_wait_r(offs_t offset);
	void k051937_wait_w(offs_t offset, uint8_t data);
	uint8_t k051960_wait_r(offs_t offset);
	void k051960_wait_w(offs_t offset, uint8_t data);
	static int wait_env(const char *name, const char *fallback, int default_value = 0);
	void apply_wait(cpu_device *cpu, int base_wait, bool is_write, int cat = 0);
	void cpuA_ctrl_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	void cpuB_irqenable_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	void cpuB_irqtrigger_w(uint16_t data);
	void sound_irq_w(uint16_t data);
	uint16_t gfxrom_r(offs_t offset);
	void gfxram_w(offs_t offset, uint16_t data, uint16_t mem_mask = ~0);
	void sound_bank_w(uint8_t data);
	uint32_t screen_update(screen_device &screen, bitmap_ind16 &bitmap, const rectangle &cliprect);
	INTERRUPT_GEN_MEMBER(cpuA_interrupt);
	TIMER_DEVICE_CALLBACK_MEMBER(sub_scanline);
	TIMER_DEVICE_CALLBACK_MEMBER(eat_resume);
	required_device<timer_device> m_eat_timer;
	TIMER_DEVICE_CALLBACK_MEMBER(sub_eat_resume);
	required_device<timer_device> m_sub_eat_timer;
	void volume_callback(uint8_t data);
	K052109_CB_MEMBER(tile_callback);
	K051960_CB_MEMBER(sprite_callback);

	void main_map(address_map &map) ATTR_COLD;
	void sub_map(address_map &map) ATTR_COLD;
	void sound_map(address_map &map) ATTR_COLD;
};


/***************************************************************************

  Callbacks for the K052109

***************************************************************************/

K052109_CB_MEMBER(gradius3_state::tile_callback)
{
	static const int layer_colorbase[] = { 0 / 16, 512 / 16, 768 / 16 };

	/* (color & 0x02) is flip y handled internally by the 052109 */
	code |= ((color & 0x01) << 8) | ((color & 0x1c) << 7);
	color = layer_colorbase[layer] + ((color & 0xe0) >> 5);
}


/***************************************************************************

  Callbacks for the K051960

***************************************************************************/

K051960_CB_MEMBER(gradius3_state::sprite_callback)
{
	enum { sprite_colorbase = 256 / 16 };

	static const int primask[2][4] =
	{
		{
			GFX_PMASK_1 | GFX_PMASK_4,
			GFX_PMASK_1,
			GFX_PMASK_1 | GFX_PMASK_4,
			GFX_PMASK_1 | GFX_PMASK_2 | GFX_PMASK_4
		},
		{
			GFX_PMASK_2 | GFX_PMASK_4,
			GFX_PMASK_4,
			0,
			GFX_PMASK_1 | GFX_PMASK_2 | GFX_PMASK_4
		}
	};

	const int pri = ((color & 0x60) >> 5);

	priority = primask[m_priority][pri];

	code |= (color & 0x01) << 13;
	color = sprite_colorbase + ((color & 0x1e) >> 1);
}


/***************************************************************************

  Start the video hardware emulation.

***************************************************************************/

void gradius3_state::device_post_load()
{
	m_k052109->gfx(0)->mark_all_dirty();
}


/***************************************************************************

  Display refresh

***************************************************************************/

uint32_t gradius3_state::screen_update(screen_device &screen, bitmap_ind16 &bitmap, const rectangle &cliprect)
{
	/* TODO: this kludge enforces the char banks. For some reason, they don't work otherwise. */
	m_k052109->write(0x1d80, 0x10);
	m_k052109->write(0x1f00, 0x32);

	screen.priority().fill(0, cliprect);
	if (m_priority == 0)
	{
		m_k052109->tilemap_draw(screen, bitmap, cliprect, 1, TILEMAP_DRAW_OPAQUE, 2);
		m_k052109->tilemap_draw(screen, bitmap, cliprect, 2, 0, 4);
		m_k052109->tilemap_draw(screen, bitmap, cliprect, 0, 0, 1);
	}
	else
	{
		m_k052109->tilemap_draw(screen, bitmap, cliprect, 0, TILEMAP_DRAW_OPAQUE, 1);
		m_k052109->tilemap_draw(screen, bitmap, cliprect, 1, 0, 2);
		m_k052109->tilemap_draw(screen, bitmap, cliprect, 2, 0, 4);
	}

	m_k051960->k051960_sprites_draw(bitmap, cliprect, screen.priority(), -1, -1);
	return 0;
}


/***************************************************************************

  Memory handlers

***************************************************************************/

uint16_t gradius3_state::gfxrom_r(offs_t offset)
{
	return (m_gfxrom[2 * offset + 1] << 8) | m_gfxrom[2 * offset];
}

void gradius3_state::gfxram_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	const uint16_t oldword = m_gfxram[offset];

	COMBINE_DATA(&m_gfxram[offset]);

	if (oldword != m_gfxram[offset])
		m_k052109->gfx(0)->mark_dirty(offset / 16);
}


uint16_t gradius3_state::k052109_halfword_r(offs_t offset)
{
	return m_k052109->read(offset);
}

void gradius3_state::k052109_halfword_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	if (ACCESSING_BITS_0_7)
		m_k052109->write(offset, data & 0xff);

	/* is this a bug in the game or something else? */
	if (!ACCESSING_BITS_0_7)
	{
		m_k052109->write(offset, (data >> 8) & 0xff);
		LOGMASKED(LOG_GFX, "%s: half %04x = %04x & %04x\n", machine().describe_context(), offset, data, mem_mask);
	}
}

// --- experimental video-bus wait states (env-tunable) ---
// Defaults (hardware-like stage 4 timing, no env vars needed):
//   G3W_MODE=phase G3W_PHASE_BASE=0 G3W_PHASE=8 G3W_SUBIRQ_SWAP=1
//   G3W_PHASE_SCOPE=1 G3W_DMA_OFFSET_CYC=125 G3W_DMA_SCALE=95
//   G3W_SHARED_MAIN=5
//   G3W_SHARED_WINDOW=232-247 G3W_ACTIVE_ONLY=0
// Any env var, when set, overrides its default (including 0 to disable).
// G3W_MAIN: main CPU tile (K052109) + gfxram access wait cycles (default 6)
// G3W_SUB:  sub CPU tile + gfxram access wait cycles (default 0)
// G3W_OBJ:  sub CPU object (K051960/K051937) access wait cycles (default 0)
// G3W_MAIN_TILE/G3W_MAIN_GFX/G3W_SUB_TILE/G3W_SUB_GFX override individually

// G3W_HIST=1: vpos histogram (16-line bins) of access categories, printed
// once at frame 12000. Categories: 0 main shared w, 1 main shared r,
// 2 sub shared r, 3 sub shared w, 4 main tile w, 5 main gfx w, 6 sub obj w
static uint64_t g3w_hist[7][17];
static uint64_t g3w_hist_frame = 0;
static void g3w_hist_add(int cat, int vpos)
{
	static const int on = std::getenv("G3W_HIST") ? 1 : 0;
	if (on && g3w_hist_frame >= 9000 && g3w_hist_frame < 11000) g3w_hist[cat][vpos >> 4]++;
}

int gradius3_state::wait_env(const char *name, const char *fallback, int default_value)
{
	const char *v = std::getenv(name);
	if (!v && fallback)
		v = std::getenv(fallback);
	return v ? std::atoi(v) : default_value;
}


// Bus contention model: G3W_CONTENTION_W cycles eaten when main accesses
// shared/tile within G3W_CONTENTION_WINDOW cycles (10MHz) after a sub
// shared/obj/tile access, and vice versa (G3W_CONTENTION_SUB=1).
static attotime g3w_last_sub_bus = attotime::zero;
static attotime g3w_last_main_bus = attotime::zero;
// G3W_RV2=1: rendezvous trace. Logs IRQ mask transitions (main ctrl bit5,
// sub irq mask bits0-2) with 10MHz tick timestamp/frame/vpos/hpos/pc, plus
// per-main-handler access counts by category (printed at handler exit).
// Categories: 1 main tile, 2 sub tile, 3 main gfx, 4 sub gfx, 5 sub obj,
// 6 main shared, 7 sub shared; suffix r/w. Also G3W_SUBIRQ_SWAP=1 selects
// jtgrad3 IRQ assignment (sub IRQ1@16 mask0, IRQ2@240 mask1) instead of
// MAME's (IRQ1@240 mask0, IRQ2@16 mask1), and G3W_MAINIRQ1=1 adds main
// IRQ1@16 gated by ctrl bit4 (jtgrad3 main din bits 6/5/4 = IRQ4/2/1).
static uint64_t g3w_rv_counts[8][2];
static int g3w_rv_on() { static const int on = std::getenv("G3W_RV2") ? 1 : 0; return on; }
static int g3w_rv3_on() { static const int on = std::getenv("G3W_RV3") ? 1 : 0; return on; }
void gradius3_state::apply_wait(cpu_device *cpu, int base_wait, bool is_write, int cat)
{
	if (cat >= 1 && cat <= 7)
		g3w_rv_counts[cat][is_write ? 1 : 0]++;
	// G3W_MODE=fixed (default): eat base_wait cycles per access
	// G3W_MODE=slot: wait until next grant window; period=G3W_SLOT_PERIOD
	//   (default: base_wait if >0 else 8), phase=G3W_SLOT_PHASE.
	//   Grant windows are aligned to the CPU cycle counter, which is
	//   phase-locked to the screen dot clock (both derived from XTALs,
	//   10MHz CPU vs 6MHz dot clock), approximating bus arbitration
	//   against video fetch slots.
	// G3W_ACTIVE_ONLY=1: apply only during active display (vpos 16..239,
	//   hpos 0..319); no wait in blanking.
	// G3W_WRITE_ONLY=1 / G3W_READ_ONLY=1: restrict by access direction.
	static const char *mode_env = std::getenv("G3W_MODE");
	static const char *mode = mode_env ? mode_env : "phase";
	static const int slot_period_env = wait_env("G3W_SLOT_PERIOD", nullptr);
	static const int slot_phase = wait_env("G3W_SLOT_PHASE", nullptr);
	static const int active_only = wait_env("G3W_ACTIVE_ONLY", nullptr, 0);
	static const int write_only = wait_env("G3W_WRITE_ONLY", nullptr);
	static const int read_only = wait_env("G3W_READ_ONLY", nullptr);
	static const int frame_eat2 = wait_env("G3W_FRAME_EAT", nullptr);
	if (frame_eat2 > 0 && cpu == &*m_maincpu)
	{
		static u64 last_frame = ~0ULL;
		const u64 fn = m_screen->frame_number();
		if (fn != last_frame) { last_frame = fn; cpu->suspend(SUSPEND_REASON_HALT, true); m_eat_timer->adjust(attotime::from_ticks(frame_eat2, 10000000)); }
	}

	// --- Phase-synchronised main tile wait (G3W_MODE=phase) ---
	// jtgrad3 analysis (report_jtgrad3.md): a main tile access is granted
	// on a 24MHz arbiter edge, sync1 samples the grant on the next p1h
	// edge (3MHz slot = 16 ticks @48MHz), sync2 one 6MHz pixel later
	// (+8 ticks), DTACK after sync2.  Delay 10-25 ticks @48MHz =
	// 2.1-5.2 CPU cycles @10MHz, avg ~3.6.  Unlike G3W_MODE=arb this
	// applies ONLY to main-CPU tile access by default (the only
	// category measured to drive stage-4 span); other categories get
	// no wait at all in this mode.
	// Env: G3W_PHASE (slot phase 0..15 ticks, default 8),
	//      G3W_PHASE_SLOT (slot period ticks, default 16),
	//      G3W_PHASE_SYNC2 (sync2 delay ticks, default 8),
	//      G3W_PHASE_BASE / G3W_PHASE_BASE_FRAC (extra cycles/access,
	//        frac = hundredths, may be negative via BASE),
	//      G3W_PHASE_ACTIVE_ONLY (1=no wait in blanking, default 0),
	//      G3W_PHASE_SCOPE (0=main tile, 1=+main gfx, 2=all tile/gfx/obj),
	//      G3W_PHASE_ROUND (1=ceil each access, default 0=fractional
	//        accumulator carrying the tick->cycle remainder, so the
	//        average wait is the true 3.6clk not ceil-biased).
	if (mode && mode[0] == 'p')
	{
		static const int ph_phase = wait_env("G3W_PHASE", nullptr, 8);
		static const int ph_slot = wait_env("G3W_PHASE_SLOT", nullptr, 16);
		static const int ph_sync2 = wait_env("G3W_PHASE_SYNC2", nullptr, 8);
		static const int ph_base = wait_env("G3W_PHASE_BASE", nullptr);
		static const int ph_base_frac = wait_env("G3W_PHASE_BASE_FRAC", nullptr);
		static const int ph_active = wait_env("G3W_PHASE_ACTIVE_ONLY", nullptr);
		static const int ph_scope = wait_env("G3W_PHASE_SCOPE", nullptr, 1);
		static const int ph_round = wait_env("G3W_PHASE_ROUND", nullptr);
		static int64_t ph_acc = 0; // numerator remainder, units tick*10
		const bool in_scope = (cat == 1) || (ph_scope >= 1 && cat == 3) ||
				(ph_scope >= 2 && cat >= 2 && cat <= 5);
		if (!in_scope && cat < 6)
			return;
		if (cat >= 6)
		{
			// shared-RAM fixed wait still applies in phase mode
			if (base_wait > 0)
				cpu->eat_cycles(base_wait);
			return;
		}
		if (ph_active)
		{
			const int vpos = m_screen->vpos();
			const int hpos = m_screen->hpos();
			if (vpos < 16 || vpos >= 240 || hpos >= 320)
				return;
		}
		const bool is_main = (cpu == &*m_maincpu);
		const int64_t t = cpu->local_time().as_ticks(48000000);
		// arbiter edge: main on even 48MHz tick, sub on odd
		int64_t grant = t;
		if ((grant & 1) != (is_main ? 0 : 1))
			grant++;
		// sync1: next 3MHz slot edge strictly after grant sampling point
		const int64_t rel = grant - ph_phase;
		int64_t sync1 = ph_phase + ((rel + ph_slot - 1) / ph_slot) * ph_slot;
		if (sync1 < grant)
			sync1 += ph_slot;
		const int64_t done = sync1 + ph_sync2;
		const int64_t wait_ticks = done - t;
		int w;
		if (ph_round)
		{
			w = int((wait_ticks * 10 + 47) / 48);
		}
		else
		{
			ph_acc += wait_ticks * 10 + int64_t(ph_base_frac) * 48 / 100;
			w = int(ph_acc / 48);
			ph_acc -= int64_t(w) * 48;
		}
		w += ph_base;
		if (ph_round && ph_base_frac > 0)
		{
			static int frac_acc = 0;
			frac_acc += ph_base_frac;
			if (frac_acc >= 100) { frac_acc -= 100; w += 1; }
		}
		if (w > 0)
			cpu->eat_cycles(w);
		return;
	}

	// --- Cycle-level bus arbitration model (G3W_MODE=arb) ---
	// Faithful to jtgrad3 (FPGA) structure:
	//  * Tile/gfxchar bus is a mutex between main (a side) and sub (b side),
	//    arbitrated on opposite phases of the 24MHz clock; main wins ties.
	//  * Grant is synchronised to the 6MHz pixel clock: sync1 sampled on a
	//    p1h pixel edge (every 2 pixels), sync2 on the next pixel edge;
	//    DTACK only after sync2. Bus is held until DTACK, so the other CPU
	//    requesting meanwhile waits for the whole access (contention).
	//  * Object (K051960/937) access: obj_sync set on a p1h pixel edge.
	//  * Shared RAM: no wait (as in FPGA).
	// Time base: 48MHz ticks (half of 24MHz) from CPU local_time.
	// Env: G3W_ARB_PHASE (p1h phase, 0..7 in 48MHz ticks, default 0),
	//      G3W_ARB_BASE (extra CPU cycles/access, default 0),
	//      G3W_ARB_SUB (extra CPU cycles on sub tile/obj, default 0),
	//      G3W_ARB_OBJ (0=obj free, default 1),
	//      G3W_ARB_BLANK_FREE (1=no wait in blanking, default 0),
	//      G3W_ARB_NOMUTEX (1=sync only, no main/sub contention).
	// Use with a fine scheduler quantum (G3W_QUANTUM_HZ, e.g. 300000) so
	// the two CPUs stay phase-locked; eat_cycles then approximates DTACK.
	if (mode && mode[0] == 'a' && cat >= 1 && cat <= 7)
	{
		static const int arb_phase = wait_env("G3W_ARB_PHASE", nullptr);
		static const int arb_base = wait_env("G3W_ARB_BASE", nullptr);
		static const int arb_base_frac = wait_env("G3W_ARB_BASE_FRAC", nullptr);
		static int arb_frac_acc = 0;
		static const int arb_sub = wait_env("G3W_ARB_SUB", nullptr);
		static const int arb_obj = wait_env("G3W_ARB_OBJ", nullptr, 1);
		static const int arb_blank_free = wait_env("G3W_ARB_BLANK_FREE", nullptr);
		static const int arb_nomutex = wait_env("G3W_ARB_NOMUTEX", nullptr);
		static int64_t bus_free = 0; // 48MHz tick when tile bus becomes free
		if (cat == 5 && !arb_obj)
			return;
		if (arb_blank_free)
		{
			const int vpos = m_screen->vpos();
			if (vpos < 16 || vpos >= 240)
				return;
		}
		const bool is_main = (cpu == &*m_maincpu);
		const int64_t t = cpu->local_time().as_ticks(48000000);
		if (cat >= 6)
		{
			// Shared-RAM mutex: single-port SRAM arbitrated between CPUs.
			// G3W_ARB_SHARED_HOLD = hold time in 48MHz ticks (default 0=off).
			static const int sh_hold = wait_env("G3W_ARB_SHARED_HOLD", nullptr);
			static int64_t sh_free = 0;
			if (sh_hold <= 0)
				return;
			int64_t start = t > sh_free ? t : sh_free;
			if ((start & 1) != (is_main ? 0 : 1))
				start++;
			sh_free = start + sh_hold;
			int w = int(((sh_free - t) * 10 + 47) / 48);
			if (w > 0)
				cpu->eat_cycles(w);
			return;
		}
		int64_t start = t;
		if (cat != 5 && !arb_nomutex && bus_free > start)
			start = bus_free; // wait for other CPU's access to finish
		// arbiter phase: main granted on 24MHz edge (even 48MHz tick),
		// sub on opposite phase (odd tick)
		int64_t grant = start;
		if (cat != 5)
		{
			const int want = is_main ? 0 : 1;
			if ((grant & 1) != want)
				grant++;
		}
		// pixel sync: 6MHz pixel = 8 ticks @48MHz; p1h edge every 16 ticks
		const int64_t rel = grant - arb_phase;
		int64_t sync1 = arb_phase + ((rel + 15) / 16) * 16;
		if (sync1 < grant)
			sync1 += 16;
		int64_t done = (cat == 5) ? sync1 : sync1 + 8; // sync2 = +1 pixel
		if (cat != 5 && !arb_nomutex)
			bus_free = done;
		// wait in CPU cycles (10MHz): ticks@48MHz * 10/48, rounded up,
		// minus nominal bus cycle already in instruction timing (env base)
		int64_t wait_ticks = done - t;
		int w = int((wait_ticks * 10 + 47) / 48) + arb_base + (is_main ? 0 : arb_sub);
		if (arb_base_frac > 0) { arb_frac_acc += arb_base_frac; if (arb_frac_acc >= 100) { arb_frac_acc -= 100; w += 1; } }
		if (w > 0)
			cpu->eat_cycles(w);
		return;
	}

	static const int cont_w = wait_env("G3W_CONTENTION_W", nullptr);
	if (cont_w > 0)
	{
		static const int cont_win = wait_env("G3W_CONTENTION_WINDOW", nullptr, 16);
		static const int cont_sub = wait_env("G3W_CONTENTION_SUB", nullptr);
		const attotime now = machine().time();
		if (cpu == &*m_maincpu)
		{
			if ((now - g3w_last_sub_bus) < attotime::from_ticks(cont_win, 10000000))
				cpu->eat_cycles(cont_w);
			g3w_last_main_bus = now;
		}
		else if (cpu == &*m_subcpu)
		{
			if (cont_sub && (now - g3w_last_main_bus) < attotime::from_ticks(cont_win, 10000000))
				cpu->eat_cycles(cont_w);
			g3w_last_sub_bus = now;
		}
	}
	static const int frac_pct = wait_env("G3W_MAIN_FRAC", "G3W_FRAC_PCT"); // 0-99: extra +1 cycle on frac_pct% of accesses (deterministic accumulator), avg wait = base + frac/100
	static int frac_acc = 0;
	static const int blank_wait = wait_env("G3W_BLANK_WAIT", nullptr); // wait during blanking when ACTIVE_ONLY (default 0=free)
	if (base_wait <= 0)
		return; // category not enabled
	if (write_only && !is_write)
		return;
	if (read_only && is_write)
		return;
	if (active_only)
	{
		const int vpos = m_screen->vpos();
		const int hpos = m_screen->hpos();
		if (vpos < 16 || vpos >= 240 || hpos >= 320)
		{
			if (blank_wait > 0 && !(mode && mode[0] == 's'))
				cpu->eat_cycles(blank_wait);
			return;
		}
	}
	if (mode && mode[0] == 's') // slot
	{
		const int period = slot_period_env > 0 ? slot_period_env : (base_wait > 0 ? base_wait : 8);
		const uint64_t cyc = cpu->total_cycles();
		const int rem = int((cyc + slot_phase) % uint64_t(period));
		const int w = rem ? (period - rem) : 0;
		if (w)
			cpu->eat_cycles(w);
	}
	else if (base_wait > 0)
	{
		int w = base_wait;
		if (frac_pct > 0)
		{
			frac_acc += frac_pct;
			if (frac_acc >= 100) { frac_acc -= 100; w += 1; }
		}
		cpu->eat_cycles(w);
	}
}

uint16_t gradius3_state::k052109_main_r(offs_t offset)
{
	static const int w = wait_env("G3W_MAIN_TILE", "G3W_MAIN", 6);
	apply_wait(m_maincpu, w, false, 1);
	return k052109_halfword_r(offset);
}

void gradius3_state::k052109_main_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	g3w_hist_add(4, m_screen->vpos());
	static const int w = wait_env("G3W_MAIN_TILE", "G3W_MAIN", 6);
	apply_wait(m_maincpu, w, true, 1);
	k052109_halfword_w(offset, data, mem_mask);
}

uint16_t gradius3_state::k052109_sub_r(offs_t offset)
{
	static const int w = wait_env("G3W_SUB_TILE", "G3W_SUB");
	apply_wait(m_subcpu, w, false, 2);
	return k052109_halfword_r(offset);
}

void gradius3_state::k052109_sub_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	static const int w = wait_env("G3W_SUB_TILE", "G3W_SUB");
	apply_wait(m_subcpu, w, true, 2);
	k052109_halfword_w(offset, data, mem_mask);
}

void gradius3_state::gfxram_main_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	g3w_hist_add(5, m_screen->vpos());
	static const int w = wait_env("G3W_MAIN_GFX", "G3W_MAIN", 6);
	apply_wait(m_maincpu, w, true, 3);
	gfxram_w(offset, data, mem_mask);
}

void gradius3_state::gfxram_sub_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	static const int w = wait_env("G3W_SUB_GFX", "G3W_SUB");
	apply_wait(m_subcpu, w, true, 4);
	gfxram_w(offset, data, mem_mask);
}

uint8_t gradius3_state::k051937_wait_r(offs_t offset)
{
	static const int w = wait_env("G3W_OBJ", nullptr);
	apply_wait(m_subcpu, w, false, 5);
	const uint8_t r = m_k051960->k051937_r(offset);
	if (g3w_rv3_on() && (offset & 7) == 0)
	{
		static int last_busy = -1; static int64_t first_t = 0;
		const int busy = r & 1;
		const int64_t t = m_subcpu->local_time().as_ticks(10000000);
		if (busy && last_busy != 1) first_t = t;
		if (!busy && last_busy == 1)
			std::fprintf(stderr, "RV3 DMAPOLLEND t=%lld f=%llu v=%d h=%d pc=%06x first=%lld\n",
				(long long)t, (unsigned long long)m_screen->frame_number(), m_screen->vpos(), m_screen->hpos(),
				m_subcpu->pc(), (long long)first_t);
		last_busy = busy;
	}
	return r;
}

void gradius3_state::k051937_wait_w(offs_t offset, uint8_t data)
{
	static const int w = wait_env("G3W_OBJ", nullptr);
	apply_wait(m_subcpu, w, true, 5);
	m_k051960->k051937_w(offset, data);
}

uint8_t gradius3_state::k051960_wait_r(offs_t offset)
{
	static const int w = wait_env("G3W_OBJ", nullptr);
	apply_wait(m_subcpu, w, false, 5);
	return m_k051960->k051960_r(offset);
}

void gradius3_state::k051960_wait_w(offs_t offset, uint8_t data)
{
	g3w_hist_add(6, m_screen->vpos());
	// G3W_OBJ_DEADLINE=<scanline>: if sub still writing object RAM after
	// deadline (sprite DMA window missed), suspend sub until next vblank
	// (240) once per frame. G3W_OBJ_DEADLINE_MODE=1: until scanline 16.
	static const char *odl_s = std::getenv("G3W_OBJ_DEADLINE");
	static const int odl = odl_s ? std::atoi(odl_s) : -1;
	if (odl >= 0)
	{
		const int vpos = m_screen->vpos();
		if (vpos > odl && vpos < 240)
		{
			static u64 last_frame = ~0ULL;
			const u64 fn = m_screen->frame_number();
			if (fn != last_frame)
			{
				last_frame = fn;
				static const int mode = wait_env("G3W_OBJ_DEADLINE_MODE", nullptr);
				const int target = mode == 1 ? (264 + 16) : 240;
				const int dots = (target - vpos) * 384 - m_screen->hpos();
				if (dots > 0)
				{
					m_subcpu->suspend(SUSPEND_REASON_HALT, true);
					m_sub_eat_timer->adjust(attotime::from_ticks(dots, 6000000));
				}
			}
		}
	}
	static const int w = wait_env("G3W_OBJ", nullptr);
	apply_wait(m_subcpu, w, true, 5);
	m_k051960->k051960_w(offset, data);
}


// Shared RAM (main 0x100000 / sub 0x200000): rendezvous flag area.
// G3W_TRACE_SHARED=1 logs access counts per PC/offset at powers of two.
// G3W_SHARED_MAIN / G3W_SHARED_SUB: per-access wait cycles (apply_wait).

void gradius3_state::shared_trace(const char *who, bool is_write, offs_t offset, uint16_t data)
{
	static const int trace = wait_env("G3W_TRACE_SHARED", nullptr);
	if (!trace)
		return;
	static std::unordered_map<uint64_t, uint64_t> counts;
	cpu_device *cpu = (who[0] == 'm') ? &*m_maincpu : &*m_subcpu;
	const uint64_t key = (uint64_t(cpu->pc()) << 20) | (uint64_t(offset) << 2) | (is_write ? 2 : 0) | (who[0] == 's' ? 1 : 0);
	const uint64_t c = ++counts[key];
	if ((c & (c - 1)) == 0 && c >= 1024)
		std::fprintf(stderr, "SHARED %s %c pc=%06x off=%04x data=%04x count=%llu frame=%llu vpos=%d\n",
			who, is_write ? 'w' : 'r', cpu->pc(), offset, data,
			(unsigned long long)c, (unsigned long long)m_screen->frame_number(), m_screen->vpos());
}

static bool g3w_in_window(int vpos)
{
	static const char *win = std::getenv("G3W_SHARED_WINDOW");
	static const int lo = win ? std::atoi(win) : 232;
	static const int hi = win ? (std::strchr(win, '-') ? std::atoi(std::strchr(win, '-') + 1) : 263) : 247;
	return vpos >= lo && vpos <= hi;
}

// G3W_RV2 poll trace: main spinning on shared flag 0x3936 (sprite build
// busy, word offset 0x1c9b high byte) at pc 0x42c0/0x4372/0x43d4/0x4432.
static void g3w_poll_trace(gradius3_state *st, cpu_device *cpu, screen_device *screen, uint16_t val)
{
	static int64_t start_t = -1; static uint64_t count = 0; static int64_t last_t = 0;
	const int64_t t = st->machine().time().as_ticks(10000000);
	if (val & 0xff00)
	{
		if (start_t < 0) { start_t = t; count = 0;
			std::fprintf(stderr, "RV2 POLLSTART t=%lld f=%llu v=%d h=%d pc=%06x\n", (long long)t,
				(unsigned long long)screen->frame_number(), screen->vpos(), screen->hpos(), cpu->pc()); }
		count++; last_t = t;
	}
	else if (start_t >= 0)
	{
		std::fprintf(stderr, "RV2 POLLEND t=%lld f=%llu v=%d h=%d pc=%06x wait=%lld count=%llu\n", (long long)t,
			(unsigned long long)screen->frame_number(), screen->vpos(), screen->hpos(), cpu->pc(),
			(long long)(t - start_t), (unsigned long long)count);
		start_t = -1;
	}
	(void)last_t;
}

uint16_t gradius3_state::shared_main_r(offs_t offset)
{
	g3w_hist_add(1, m_screen->vpos());
	if (g3w_rv_on() && offset == 0x1c9b)
		g3w_poll_trace(this, m_maincpu, m_screen, m_sharedram[offset]);
	if (g3w_rv3_on() && offset == 0x1c9b)
	{
		static int64_t last_poll_t = -1000000;
		const int64_t t = m_maincpu->local_time().as_ticks(10000000);
		if (t - last_poll_t > 1000)
			std::fprintf(stderr, "RV3 POLLFIRST t=%lld f=%llu v=%d h=%d pc=%06x val=%04x mtile=%llu,%llu mgfx=%llu msh=%llu,%llu\n",
				(long long)t, (unsigned long long)m_screen->frame_number(), m_screen->vpos(), m_screen->hpos(),
				m_maincpu->pc(), m_sharedram[offset],
				(unsigned long long)g3w_rv_counts[1][0], (unsigned long long)g3w_rv_counts[1][1],
				(unsigned long long)g3w_rv_counts[3][1],
				(unsigned long long)g3w_rv_counts[6][0], (unsigned long long)g3w_rv_counts[6][1]);
		last_poll_t = t;
	}
	static const int w = wait_env("G3W_SHARED_MAIN", nullptr, 5);
	if (g3w_in_window(m_screen->vpos())) apply_wait(m_maincpu, w, false, 6);
	shared_trace("main", false, offset, m_sharedram[offset]);
	return m_sharedram[offset];
}

void gradius3_state::shared_main_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	g3w_hist_add(0, m_screen->vpos());
	if (std::getenv("G3W_LASTWRITE"))
	{
		static u64 cur_frame = ~0ULL; static int last_vpos = -1; static uint64_t hist[17];
		const u64 fn = m_screen->frame_number();
		if (fn != cur_frame)
		{
			if (cur_frame >= 9000 && cur_frame < 11000 && last_vpos >= 0) hist[last_vpos >> 4]++;
			if (fn == 11000) { std::fprintf(stderr, "LASTWRITE"); for (int b = 0; b < 17; b++) std::fprintf(stderr, " %llu", (unsigned long long)hist[b]); std::fprintf(stderr, "\n"); }
			cur_frame = fn; last_vpos = -1;
		}
		last_vpos = m_screen->vpos();
	}
	if (std::getenv("G3W_RVTRACE") && offset == 0x1ca8)
	{
		static uint64_t hist[17]; static u64 last_fn = ~0ULL;
		const u64 fn = m_screen->frame_number();
		if (fn >= 9000 && fn < 11000 && fn != last_fn) { last_fn = fn; hist[m_screen->vpos() >> 4]++; }
		if (fn == 11000 && last_fn != fn) { last_fn = fn; std::fprintf(stderr, "RVINC"); for (int b = 0; b < 17; b++) std::fprintf(stderr, " %llu", (unsigned long long)hist[b]); std::fprintf(stderr, "\n"); }
	}
	static const int w = wait_env("G3W_SHARED_MAIN", nullptr, 5);
	if (g3w_in_window(m_screen->vpos())) apply_wait(m_maincpu, w, true, 6);
	shared_trace("main", true, offset, data);
	COMBINE_DATA(&m_sharedram[offset]);
}

uint16_t gradius3_state::shared_sub_r(offs_t offset)
{
	g3w_hist_add(2, m_screen->vpos());
	static const int w = wait_env("G3W_SHARED_SUB", nullptr);
	apply_wait(m_subcpu, w, false, 7);
	shared_trace("sub", false, offset, m_sharedram[offset]);
	return m_sharedram[offset];
}

void gradius3_state::shared_sub_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	if (g3w_rv3_on() && offset == 0x1c9b && (mem_mask & 0xff00))
	{
		const int oldv = (m_sharedram[offset] >> 8) & 0xff;
		const int newv = (data >> 8) & 0xff;
		if ((oldv == 0) != (newv == 0))
			std::fprintf(stderr, "RV3 %s t=%lld f=%llu v=%d h=%d pc=%06x val=%02x\n",
				newv ? "FLAGSET" : "FLAGCLR",
				(long long)m_subcpu->local_time().as_ticks(10000000),
				(unsigned long long)m_screen->frame_number(), m_screen->vpos(), m_screen->hpos(),
				m_subcpu->pc(), newv);
	}
	g3w_hist_add(3, m_screen->vpos());
	static const int w = wait_env("G3W_SHARED_SUB", nullptr);
	apply_wait(m_subcpu, w, true, 7);
	shared_trace("sub", true, offset, data);
	COMBINE_DATA(&m_sharedram[offset]);
}

void gradius3_state::cpuA_ctrl_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	if (ACCESSING_BITS_8_15)
	{
		data >>= 8;

		/* bits 0-1 are coin counters */
		machine().bookkeeping().coin_counter_w(0, BIT(data, 0));
		machine().bookkeeping().coin_counter_w(1, BIT(data, 1));

		/* bit 2 selects layer priority */
		m_priority = BIT(data, 2);

		/* bit 3 enables cpu B */
		m_subcpu->set_input_line(INPUT_LINE_RESET, BIT(data, 3) ? CLEAR_LINE : ASSERT_LINE);

		/* bit 5 enables irq */
		if (g3w_rv3_on() && BIT(data, 5) != m_irqAen)
			std::fprintf(stderr, "RV3 %s t=%lld f=%llu v=%d h=%d pc=%06x\n",
				BIT(data, 5) ? "HANDLEREND" : "HANDLERSTART",
				(long long)m_maincpu->local_time().as_ticks(10000000),
				(unsigned long long)m_screen->frame_number(), m_screen->vpos(), m_screen->hpos(),
				m_maincpu->pc());
		if (g3w_rv_on() && BIT(data, 5) != m_irqAen)
		{
			std::fprintf(stderr, "RV2 MAINIRQ %d t=%lld f=%llu v=%d h=%d pc=%06x ctrl=%02x cnt=%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
				BIT(data, 5), (long long)machine().time().as_ticks(10000000),
				(unsigned long long)m_screen->frame_number(), m_screen->vpos(), m_screen->hpos(),
				m_maincpu->pc(), data,
				(unsigned long long)g3w_rv_counts[1][0], (unsigned long long)g3w_rv_counts[1][1],
				(unsigned long long)g3w_rv_counts[2][0], (unsigned long long)g3w_rv_counts[2][1],
				(unsigned long long)g3w_rv_counts[3][0], (unsigned long long)g3w_rv_counts[3][1],
				(unsigned long long)g3w_rv_counts[4][0], (unsigned long long)g3w_rv_counts[4][1],
				(unsigned long long)g3w_rv_counts[5][0], (unsigned long long)g3w_rv_counts[5][1],
				(unsigned long long)g3w_rv_counts[6][0], (unsigned long long)g3w_rv_counts[6][1],
				(unsigned long long)g3w_rv_counts[7][0], (unsigned long long)g3w_rv_counts[7][1]);
			if (!BIT(data, 5))
				std::memset(g3w_rv_counts, 0, sizeof(g3w_rv_counts));
		}
		m_irqAen = BIT(data, 5);
		m_ctrlA = data;

		/* other bits unknown */
		LOGMASKED(LOG_UNKNOWN, "%s: write %02x & %02x to cpuA_ctrl_w\n", machine().describe_context(), data, mem_mask >> 8);
	}
}

void gradius3_state::cpuB_irqenable_w(offs_t offset, uint16_t data, uint16_t mem_mask)
{
	if (ACCESSING_BITS_8_15)
	{
		const int nmask = (data >> 8) & 0x07;
		if (g3w_rv_on() && nmask != m_irqBmask)
			std::fprintf(stderr, "RV2 SUBIRQ %d->%d t=%lld f=%llu v=%d h=%d pc=%06x\n",
				m_irqBmask, nmask, (long long)machine().time().as_ticks(10000000),
				(unsigned long long)m_screen->frame_number(), m_screen->vpos(), m_screen->hpos(),
				m_subcpu->pc());
		m_irqBmask = nmask;
	}
}

INTERRUPT_GEN_MEMBER(gradius3_state::cpuA_interrupt)
{
	if (m_irqAen)
		device.execute().set_input_line(2, HOLD_LINE);
}


TIMER_DEVICE_CALLBACK_MEMBER(gradius3_state::eat_resume)
{
	m_maincpu->resume(SUSPEND_REASON_HALT);
}

TIMER_DEVICE_CALLBACK_MEMBER(gradius3_state::sub_eat_resume)
{
	m_subcpu->resume(SUSPEND_REASON_HALT);
}

TIMER_DEVICE_CALLBACK_MEMBER(gradius3_state::sub_scanline)
{
	int scanline = param;

	static const int subirq_swap = wait_env("G3W_SUBIRQ_SWAP", nullptr, 1);
	static const int mainirq1 = wait_env("G3W_MAINIRQ1", nullptr);
	// G3W_SUBIRQ1_LINE / G3W_SUBIRQ2_LINE override the scanlines at which
	// sub IRQ1 (mask bit0) / IRQ2 (mask bit1) are asserted.  Defaults are
	// MAME's assignment (240/16); G3W_SUBIRQ_SWAP=1 selects jtgrad3's
	// LVBL-edge assignment (16/240).  G3W_SUBIRQ_LINE is the old name for
	// the IRQ2 line.
	static const int irq1_line = wait_env("G3W_SUBIRQ1_LINE", nullptr, subirq_swap ? 16 : 240);
	static const int irq2_line = wait_env("G3W_SUBIRQ2_LINE", "G3W_SUBIRQ_LINE", subirq_swap ? 240 : 16);
	if (scanline == irq1_line && BIT(m_irqBmask, 0))
		m_subcpu->set_input_line(1, HOLD_LINE);
	if (scanline == irq2_line && BIT(m_irqBmask, 1))
		m_subcpu->set_input_line(2, HOLD_LINE);
	if (mainirq1 && scanline == 16 && BIT(m_ctrlA, 4))
		m_maincpu->set_input_line(1, HOLD_LINE);

	// G3W_FRAME_EAT: main CPU cycles stolen per frame at sprite DMA end
	// (scanline 16); G3W_VBLANK_EAT: at vblank-out (scanline 240).
	// Models DMA bus steal / rendezvous deadline pressure.
	if (std::getenv("G3W_PCSAMPLE"))
	{
		static uint64_t pc_hist[256];
		static uint64_t sub_pc_hist[256];
		const u64 fn = m_screen->frame_number();
		if (fn >= 9000 && fn < 11000)
		{
			pc_hist[(m_maincpu->pc() >> 12) & 0xff]++;
			sub_pc_hist[(m_subcpu->pc() >> 12) & 0xff]++;
		}
		if (scanline == 0 && fn == 11000)
		{
			for (int i = 0; i < 256; i++) if (pc_hist[i]) std::fprintf(stderr, "PCMAIN %03x000 %llu\n", i, (unsigned long long)pc_hist[i]);
			for (int i = 0; i < 256; i++) if (sub_pc_hist[i]) std::fprintf(stderr, "PCSUB %03x000 %llu\n", i, (unsigned long long)sub_pc_hist[i]);
		}
	}
	g3w_hist_frame = m_screen->frame_number();
	if (std::getenv("G3W_HIST") && scanline == 0 && m_screen->frame_number() == 11000)
	{
		static const char *names[7] = { "main_shared_w", "main_shared_r", "sub_shared_r", "sub_shared_w", "main_tile_w", "main_gfx_w", "sub_obj_w" };
		for (int c = 0; c < 7; c++)
		{
			std::fprintf(stderr, "HIST %s", names[c]);
			for (int b = 0; b < 17; b++) std::fprintf(stderr, " %llu", (unsigned long long)g3w_hist[c][b]);
			std::fprintf(stderr, "\n");
		}
	}
	static const int frame_eat = wait_env("G3W_FRAME_EAT", nullptr);
	static const int vblank_eat = wait_env("G3W_VBLANK_EAT", nullptr);
	if (scanline == 16 && frame_eat > 0)
		m_maincpu->eat_cycles(frame_eat);
	if (scanline == 240 && vblank_eat > 0)
		m_maincpu->eat_cycles(vblank_eat);
}

void gradius3_state::cpuB_irqtrigger_w(uint16_t data)
{
	// G3W_TRACE=1: log main->sub trigger timing (frame/vpos/hpos/pc).
	// G3W_DEADLINE=<scanline>: phase-sensitive rendezvous deadline model.
	//   If main triggers sub after deadline scanline within active display
	//   (deadline < vpos < 240), main is suspended until target boundary:
	//   G3W_DEADLINE_MODE=0 next vblank start (240), =1 next scanline 16
	//   (sprite DMA end), =2 eat G3W_DEADLINE_EAT cycles instead.
	//   Once per frame. Models: late rendezvous => logic slips a frame.
	static const int trace = wait_env("G3W_TRACE", nullptr);
	static const char *deadline_s = std::getenv("G3W_DEADLINE");
	static const int deadline = deadline_s ? std::atoi(deadline_s) : -1;
	static const int deadline_mode = wait_env("G3W_DEADLINE_MODE", nullptr);
	static const int deadline_eat = wait_env("G3W_DEADLINE_EAT", nullptr);
	const int vpos = m_screen->vpos();
	const int hpos = m_screen->hpos();
	if (trace)
		std::fprintf(stderr, "TRIG %llu %d %d %06x %04x %d\n",
			(unsigned long long)m_screen->frame_number(), vpos, hpos,
			m_maincpu->pc(), data, m_irqBmask);
	if (deadline >= 0 && vpos > deadline && vpos < 240)
	{
		static u64 last_slip_frame = ~0ULL;
		const u64 fn = m_screen->frame_number();
		if (fn != last_slip_frame)
		{
			last_slip_frame = fn;
			if (trace)
				std::fprintf(stderr, "SLIP %llu %d %d\n", (unsigned long long)fn, vpos, hpos);
			if (deadline_mode == 2)
			{
				if (deadline_eat > 0)
				{
					m_maincpu->suspend(SUSPEND_REASON_HALT, true);
					m_eat_timer->adjust(attotime::from_ticks(deadline_eat, 10000000));
				}
			}
			else
			{
				const int target = (deadline_mode == 1) ? (264 + 16) : 240;
				const int dots = (target - vpos) * 384 - hpos;
				if (dots > 0)
				{
					m_maincpu->suspend(SUSPEND_REASON_HALT, true);
					m_eat_timer->adjust(attotime::from_ticks(dots, 6000000));
				}
			}
		}
	}
	if (BIT(m_irqBmask, 2))
	{
		LOGMASKED(LOG_IRQ, "%s: trigger cpu B irq 4 %04x\n", machine().describe_context(), data);
		m_subcpu->set_input_line(4, HOLD_LINE);
	}
	else
		LOGMASKED(LOG_IRQ, "%s: MISSED cpu B irq 4 %04x\n", machine().describe_context(), data);
}

void gradius3_state::sound_irq_w(uint16_t data)
{
	m_audiocpu->set_input_line(0, HOLD_LINE); // Z80 IM1
}

void gradius3_state::sound_bank_w(uint8_t data)
{
	/* banks # for the 007232 (chip 1) */
	const int bank_A = (data >> 0) & 0x03;
	const int bank_B = (data >> 2) & 0x03;
	m_k007232->set_bank(bank_A, bank_B);
}


/***************************************************************************

  Address maps

***************************************************************************/

void gradius3_state::main_map(address_map &map)
{
	map(0x000000, 0x03ffff).rom();
	map(0x040000, 0x043fff).ram();
	map(0x080000, 0x080fff).ram().w("palette", FUNC(palette_device::write16)).share("palette");
	map(0x0c0000, 0x0c0001).w(FUNC(gradius3_state::cpuA_ctrl_w));  /* halt cpu B, irq enable, priority, coin counters, other? */
	map(0x0c8000, 0x0c8001).portr("SYSTEM");
	map(0x0c8002, 0x0c8003).portr("P1");
	map(0x0c8004, 0x0c8005).portr("P2");
	map(0x0c8006, 0x0c8007).portr("DSW3");
	map(0x0d0000, 0x0d0001).portr("DSW1");
	map(0x0d0002, 0x0d0003).portr("DSW2");
	map(0x0d8000, 0x0d8001).w(FUNC(gradius3_state::cpuB_irqtrigger_w));
	map(0x0e0000, 0x0e0001).w("watchdog", FUNC(watchdog_timer_device::reset16_w));
	map(0x0e8000, 0x0e8000).w("soundlatch", FUNC(generic_latch_8_device::write));
	map(0x0f0000, 0x0f0001).w(FUNC(gradius3_state::sound_irq_w));
	map(0x100000, 0x103fff).rw(FUNC(gradius3_state::shared_main_r), FUNC(gradius3_state::shared_main_w)).share("sharedram");
	map(0x14c000, 0x153fff).rw(FUNC(gradius3_state::k052109_main_r), FUNC(gradius3_state::k052109_main_w));
	map(0x180000, 0x19ffff).ram().w(FUNC(gradius3_state::gfxram_main_w)).share("k052109");
}


void gradius3_state::sub_map(address_map &map)
{
	map(0x000000, 0x0fffff).rom();
	map(0x100000, 0x103fff).ram();
	map(0x140000, 0x140001).w(FUNC(gradius3_state::cpuB_irqenable_w));
	map(0x200000, 0x203fff).rw(FUNC(gradius3_state::shared_sub_r), FUNC(gradius3_state::shared_sub_w)).share("sharedram");
	map(0x24c000, 0x253fff).rw(FUNC(gradius3_state::k052109_sub_r), FUNC(gradius3_state::k052109_sub_w));
	map(0x280000, 0x29ffff).ram().w(FUNC(gradius3_state::gfxram_sub_w)).share("k052109");
	map(0x2c0000, 0x2c000f).rw(FUNC(gradius3_state::k051937_wait_r), FUNC(gradius3_state::k051937_wait_w)).umask16(0x00ff);
	map(0x2c0800, 0x2c0fff).rw(FUNC(gradius3_state::k051960_wait_r), FUNC(gradius3_state::k051960_wait_w)).umask16(0x00ff);
	map(0x400000, 0x5fffff).r(FUNC(gradius3_state::gfxrom_r));     /* gfx ROMs are mapped here, and copied to RAM */
}


void gradius3_state::sound_map(address_map &map)
{
	map(0x0000, 0xefff).rom();
	map(0xf000, 0xf000).w(FUNC(gradius3_state::sound_bank_w));             /* 007232 bankswitch */
	map(0xf010, 0xf010).r("soundlatch", FUNC(generic_latch_8_device::read));
	map(0xf020, 0xf02d).rw(m_k007232, FUNC(k007232_device::read), FUNC(k007232_device::write));
	map(0xf030, 0xf031).rw("ymsnd", FUNC(ym2151_device::read), FUNC(ym2151_device::write));
	map(0xf800, 0xffff).ram();
}


/***************************************************************************

  Input ports

***************************************************************************/

static INPUT_PORTS_START( gradius3 )
	PORT_START("SYSTEM")
	PORT_BIT( 0x01, IP_ACTIVE_LOW, IPT_COIN1 )
	PORT_BIT( 0x02, IP_ACTIVE_LOW, IPT_COIN2 )
	PORT_BIT( 0x04, IP_ACTIVE_LOW, IPT_UNKNOWN )
	PORT_BIT( 0x08, IP_ACTIVE_LOW, IPT_START1 )
	PORT_BIT( 0x10, IP_ACTIVE_LOW, IPT_START2 )
	PORT_BIT( 0x20, IP_ACTIVE_LOW, IPT_UNKNOWN )
	PORT_BIT( 0x40, IP_ACTIVE_LOW, IPT_COIN3 )
	PORT_BIT( 0x80, IP_ACTIVE_LOW, IPT_UNKNOWN )

	PORT_START("P1")
	KONAMI8_MONO_B123_UNK                       // button1 = power-up, button2 = shoot, button3 = missile

	PORT_START("P2")
	KONAMI8_COCKTAIL_B123_UNK

	PORT_START("DSW1")
	KONAMI_COINAGE_LOC(DEF_STR( Free_Play ), "Invalid", SW1)
	/* "Invalid" = both coin slots disabled */

	PORT_START("DSW2")
	PORT_DIPNAME( 0x03, 0x02, DEF_STR( Lives ) )            PORT_DIPLOCATION("SW2:1,2")
	PORT_DIPSETTING(    0x03, "2" )
	PORT_DIPSETTING(    0x02, "3" )
	PORT_DIPSETTING(    0x01, "5" )
	PORT_DIPSETTING(    0x00, "7" )
	PORT_DIPNAME( 0x04, 0x00, DEF_STR( Cabinet ) )          PORT_DIPLOCATION("SW2:3")
	PORT_DIPSETTING(    0x00, DEF_STR( Upright ) )
	PORT_DIPSETTING(    0x04, DEF_STR( Cocktail ) )
	PORT_DIPNAME( 0x18, 0x18, DEF_STR( Bonus_Life ) )       PORT_DIPLOCATION("SW2:4,5")
	PORT_DIPSETTING(    0x18, "20k and every 70k" )
	PORT_DIPSETTING(    0x10, "100k and every 100k" )
	PORT_DIPSETTING(    0x08, "50k only" )
	PORT_DIPSETTING(    0x00, "100k only" )
	PORT_DIPNAME( 0x60, 0x40, DEF_STR( Difficulty ) )       PORT_DIPLOCATION("SW2:6,7")
	PORT_DIPSETTING(    0x60, DEF_STR( Easy ) )
	PORT_DIPSETTING(    0x40, DEF_STR( Normal ) )
	PORT_DIPSETTING(    0x20, DEF_STR( Hard ) )
	PORT_DIPSETTING(    0x00, DEF_STR( Hardest ) )
	PORT_DIPNAME( 0x80, 0x00, DEF_STR( Demo_Sounds ) )      PORT_DIPLOCATION("SW2:8")
	PORT_DIPSETTING(    0x80, DEF_STR( Off ) )
	PORT_DIPSETTING(    0x00, DEF_STR( On ) )

	PORT_START("DSW3")
	PORT_DIPNAME( 0x01, 0x01, DEF_STR( Flip_Screen ) )      PORT_DIPLOCATION("SW3:1")
	PORT_DIPSETTING(    0x01, DEF_STR( Off ) )
	PORT_DIPSETTING(    0x00, DEF_STR( On ) )
	PORT_DIPNAME( 0x02, 0x02, "Upright Controls" )          PORT_DIPLOCATION("SW3:2")
	PORT_DIPSETTING(    0x02, DEF_STR( Single ) )
	PORT_DIPSETTING(    0x00, DEF_STR( Dual ) )
	PORT_SERVICE_DIPLOC( 0x04, IP_ACTIVE_LOW, "SW3:3" )
	PORT_DIPUNKNOWN_DIPLOC( 0x08, 0x08, "SW3:4" )           /* Manual says it's unused */
	PORT_BIT( 0xf0, IP_ACTIVE_LOW, IPT_UNUSED )
INPUT_PORTS_END


/***************************************************************************

  Machine configuration

***************************************************************************/

void gradius3_state::volume_callback(uint8_t data)
{
	m_k007232->set_volume(0, (data >> 4) * 0x11, 0);
	m_k007232->set_volume(1, 0, (data & 0x0f) * 0x11);
}

void gradius3_state::machine_start()
{
	save_item(NAME(m_irqAen));
	save_item(NAME(m_irqBmask));
	save_item(NAME(m_priority));
}

void gradius3_state::machine_reset()
{
	/* start with cpu B halted */
	m_subcpu->set_input_line(INPUT_LINE_RESET, ASSERT_LINE);
	m_irqAen = 0;
	m_irqBmask = 0;
	m_priority = 0;
}

void gradius3_state::gradius3(machine_config &config)
{
	/* basic machine hardware */
	M68000(config, m_maincpu, 10_MHz_XTAL);
	m_maincpu->set_addrmap(AS_PROGRAM, &gradius3_state::main_map);
	m_maincpu->set_vblank_int("screen", FUNC(gradius3_state::cpuA_interrupt));

	M68000(config, m_subcpu, 10_MHz_XTAL);
	m_subcpu->set_addrmap(AS_PROGRAM, &gradius3_state::sub_map);
	TIMER(config, "eattimer").configure_generic(FUNC(gradius3_state::eat_resume));
	TIMER(config, "subeattimer").configure_generic(FUNC(gradius3_state::sub_eat_resume));
	TIMER(config, "scantimer").configure_scanline(FUNC(gradius3_state::sub_scanline), "screen", 0, 1);
	/* 4 is triggered by cpu A, the others are unknown but required for the game to run. */

	Z80(config, m_audiocpu, 3.579545_MHz_XTAL);
	m_audiocpu->set_addrmap(AS_PROGRAM, &gradius3_state::sound_map);

	{
		const char *q = std::getenv("G3W_QUANTUM_HZ");
		config.set_maximum_quantum(attotime::from_hz(q ? std::atoi(q) : 6000));
	}

	WATCHDOG_TIMER(config, "watchdog");

	/* video hardware */
	screen_device &screen(SCREEN(config, "screen"));
	screen.set_raw(24_MHz_XTAL / 4, 384, 0, 320, 264, 16, 240);
	screen.set_screen_update(FUNC(gradius3_state::screen_update));
	screen.set_palette("palette");

	PALETTE(config, "palette").set_format(palette_device::xRGB_555, 2048).enable_shadows();

	K052109(config, m_k052109, 24_MHz_XTAL);
	m_k052109->set_palette("palette");
	m_k052109->set_screen("screen");
	m_k052109->set_tile_callback(FUNC(gradius3_state::tile_callback));
	m_k052109->set_char_ram(true);

	K051960(config, m_k051960, 24_MHz_XTAL);
	m_k051960->set_palette("palette");
	m_k051960->set_screen("screen");
	m_k051960->set_sprite_callback(FUNC(gradius3_state::sprite_callback));
	m_k051960->set_plane_order(K051960_PLANEORDER_GRADIUS3);

	/* sound hardware */
	SPEAKER(config, "speaker").front_center();

	GENERIC_LATCH_8(config, "soundlatch");

	ym2151_device &ymsnd(YM2151(config, "ymsnd", 3.579545_MHz_XTAL));
	ymsnd.add_route(0, "speaker", 1.0); // only left channel is connected
	ymsnd.add_route(1, "speaker", 0.0);

	K007232(config, m_k007232, 3.579545_MHz_XTAL);
	m_k007232->port_write().set(FUNC(gradius3_state::volume_callback));
	m_k007232->add_route(ALL_OUTPUTS, "speaker", 0.20);
}


/***************************************************************************

  ROM definitions

***************************************************************************/

ROM_START( gradius3 )
	ROM_REGION( 0x40000, "maincpu", 0 )
	ROM_LOAD16_BYTE( "945_r13.f15", 0x00000, 0x20000, CRC(cffd103f) SHA1(6bd15e8c2e6e5223d7de9b0b375f36f3e81f60ba) )
	ROM_LOAD16_BYTE( "945_r12.e15", 0x00001, 0x20000, CRC(0b968ef6) SHA1(ba28d16d94b13aac791b11d3d91df26f78e2e477) )

	ROM_REGION( 0x100000, "sub", 0 )
	ROM_LOAD16_BYTE( "945_m09.r17",  0x000000, 0x20000, CRC(b4a6df25) SHA1(85533cf140d28f6f81c0b49b8061bda0924a613a) )
	ROM_LOAD16_BYTE( "945_m08.n17",  0x000001, 0x20000, CRC(74e981d2) SHA1(e7b47a2da01ff73293d2100c48fdf00b33125af5) )
	ROM_LOAD16_BYTE( "945_l06b.r11", 0x040000, 0x20000, CRC(83772304) SHA1(a90c75a3de670b6ec5e0fc201876d463b4a76766) )
	ROM_LOAD16_BYTE( "945_l06a.n11", 0x040001, 0x20000, CRC(e1fd75b6) SHA1(6160d80a2f1bf550e85d6253cf521a96f5a644cc) )
	ROM_LOAD16_BYTE( "945_l07c.r15", 0x080000, 0x20000, CRC(c1e399b6) SHA1(e95bd478dd3beea0175bf9ee4cededb111c4ace1) )
	ROM_LOAD16_BYTE( "945_l07a.n15", 0x080001, 0x20000, CRC(96222d04) SHA1(b55700f683a556b0e73dbac9c7b4ce485420d21c) )
	ROM_LOAD16_BYTE( "945_l07d.r13", 0x0c0000, 0x20000, CRC(4c16d4bd) SHA1(01dcf169b78a1e495214b10181401d1920b0c924) )
	ROM_LOAD16_BYTE( "945_l07b.n13", 0x0c0001, 0x20000, CRC(5e209d01) SHA1(0efa1bbfdc7e2ba1e0bb96245e2bfe961258b446) )

	ROM_REGION( 0x10000, "audiocpu", 0 )
	ROM_LOAD( "945_r05.d9", 0x00000, 0x10000, CRC(c8c45365) SHA1(b9a7b736b52bca42c7b8c8ed64c8df73e0116158) ) /* Same as 945 M05, but different label */

	ROM_REGION( 0x200000, "k051960", 0 )   /* graphics (addressable by the main CPU) */
	ROM_LOAD32_WORD( "945_a02.l3",  0x000000, 0x80000, CRC(4dfffd74) SHA1(588210bac27448240ef08961f70b714b69cb3ffd) )
	ROM_LOAD32_WORD( "945_a01.h3",  0x000002, 0x80000, CRC(339d6dd2) SHA1(6a52b826aba92c75fc6a5926184948735dc20812) )
	ROM_LOAD32_BYTE( "945_l04a.k6", 0x100000, 0x20000, CRC(884e21ee) SHA1(ce86dd3a06775e5b1aa09db010dcb674e67828e7) )
	ROM_LOAD32_BYTE( "945_l04c.m6", 0x100001, 0x20000, CRC(45bcd921) SHA1(e51a8a71362a6fb55124aa1dce74519c0a3c6e3f) )
	ROM_LOAD32_BYTE( "945_l03a.e6", 0x100002, 0x20000, CRC(a67ef087) SHA1(fd63474f3bbde5dfc53ed4c1db25d6411a8b54d2) )
	ROM_LOAD32_BYTE( "945_l03c.h6", 0x100003, 0x20000, CRC(a56be17a) SHA1(1d387736144c30fcb5de54235331ab1ff70c356e) )
	ROM_LOAD32_BYTE( "945_l04b.k8", 0x180000, 0x20000, CRC(843bc67d) SHA1(cdf8421083f24ab27867ed5d08d8949da192b2b9) )
	ROM_LOAD32_BYTE( "945_l04d.m8", 0x180001, 0x20000, CRC(0a98d08e) SHA1(1e0ca51a2d45c01fa3f11950ddd387f41ddae691) )
	ROM_LOAD32_BYTE( "945_l03b.e8", 0x180002, 0x20000, CRC(933e68b9) SHA1(f3a39446ca77d17fdbd938bd5f718ae9d5570879) )
	ROM_LOAD32_BYTE( "945_l03d.h8", 0x180003, 0x20000, CRC(f375e87b) SHA1(6427b966795c907c8e516244872fe52217da62c4) )

	ROM_REGION( 0x0100, "proms", 0 )
	ROM_LOAD( "945l14.j28", 0x0000, 0x0100, CRC(c778c189) SHA1(847eaf379ba075c25911c6f83dd63ff390534f60) )  /* priority encoder (not used) */

	ROM_REGION( 0x80000, "k007232", 0 ) /* 007232 samples */
	ROM_LOAD( "945_a10.b15",  0x00000, 0x40000, CRC(1d083e10) SHA1(b116f133a7647ef7a6c373aff00e9622d9954b61) )
	ROM_LOAD( "945_l11a.c18", 0x40000, 0x20000, CRC(6043f4eb) SHA1(1c2e9ace1cfdde504b7b6158e3c3f54dc5ae33d4) )
	ROM_LOAD( "945_l11b.c20", 0x60000, 0x20000, CRC(89ea3baf) SHA1(8edcbaa7969185cfac48c02559826d1b8b081f3f) )
ROM_END

ROM_START( gradius3j )
	ROM_REGION( 0x40000, "maincpu", 0 )
	ROM_LOAD16_BYTE( "945_313.f15", 0x00000, 0x20000, CRC(706494e1) SHA1(f14fd1f01ee6a9cdcb441432608ba26dedd71b57) )
	ROM_LOAD16_BYTE( "945_312.e15", 0x00001, 0x20000, CRC(6dcd00ab) SHA1(d0cffcb00f89ccaba5fda8a64d1cb6e4af8c2f27) )

	ROM_REGION( 0x100000, "sub", 0 )
	ROM_LOAD16_BYTE( "945_m09.r17",  0x000000, 0x20000, CRC(b4a6df25) SHA1(85533cf140d28f6f81c0b49b8061bda0924a613a) )
	ROM_LOAD16_BYTE( "945_m08.n17",  0x000001, 0x20000, CRC(74e981d2) SHA1(e7b47a2da01ff73293d2100c48fdf00b33125af5) )
	ROM_LOAD16_BYTE( "945_l06b.r11", 0x040000, 0x20000, CRC(83772304) SHA1(a90c75a3de670b6ec5e0fc201876d463b4a76766) )
	ROM_LOAD16_BYTE( "945_l06a.n11", 0x040001, 0x20000, CRC(e1fd75b6) SHA1(6160d80a2f1bf550e85d6253cf521a96f5a644cc) )
	ROM_LOAD16_BYTE( "945_l07c.r15", 0x080000, 0x20000, CRC(c1e399b6) SHA1(e95bd478dd3beea0175bf9ee4cededb111c4ace1) )
	ROM_LOAD16_BYTE( "945_l07a.n15", 0x080001, 0x20000, CRC(96222d04) SHA1(b55700f683a556b0e73dbac9c7b4ce485420d21c) )
	ROM_LOAD16_BYTE( "945_l07d.r13", 0x0c0000, 0x20000, CRC(4c16d4bd) SHA1(01dcf169b78a1e495214b10181401d1920b0c924) )
	ROM_LOAD16_BYTE( "945_l07b.n13", 0x0c0001, 0x20000, CRC(5e209d01) SHA1(0efa1bbfdc7e2ba1e0bb96245e2bfe961258b446) )

	ROM_REGION( 0x10000, "audiocpu", 0 )
	ROM_LOAD( "945_m05.d9", 0x00000, 0x10000, CRC(c8c45365) SHA1(b9a7b736b52bca42c7b8c8ed64c8df73e0116158) )

	ROM_REGION( 0x200000, "k051960", 0 )   /* graphics (addressable by the main CPU) */
	ROM_LOAD32_WORD( "945_a02.l3",  0x000000, 0x80000, CRC(4dfffd74) SHA1(588210bac27448240ef08961f70b714b69cb3ffd) )
	ROM_LOAD32_WORD( "945_a01.h3",  0x000002, 0x80000, CRC(339d6dd2) SHA1(6a52b826aba92c75fc6a5926184948735dc20812) )
	ROM_LOAD32_BYTE( "945_l04a.k6", 0x100000, 0x20000, CRC(884e21ee) SHA1(ce86dd3a06775e5b1aa09db010dcb674e67828e7) )
	ROM_LOAD32_BYTE( "945_l04c.m6", 0x100001, 0x20000, CRC(45bcd921) SHA1(e51a8a71362a6fb55124aa1dce74519c0a3c6e3f) )
	ROM_LOAD32_BYTE( "945_l03a.e6", 0x100002, 0x20000, CRC(a67ef087) SHA1(fd63474f3bbde5dfc53ed4c1db25d6411a8b54d2) )
	ROM_LOAD32_BYTE( "945_l03c.h6", 0x100003, 0x20000, CRC(a56be17a) SHA1(1d387736144c30fcb5de54235331ab1ff70c356e) )
	ROM_LOAD32_BYTE( "945_l04b.k8", 0x180000, 0x20000, CRC(843bc67d) SHA1(cdf8421083f24ab27867ed5d08d8949da192b2b9) )
	ROM_LOAD32_BYTE( "945_l04d.m8", 0x180001, 0x20000, CRC(0a98d08e) SHA1(1e0ca51a2d45c01fa3f11950ddd387f41ddae691) )
	ROM_LOAD32_BYTE( "945_l03b.e8", 0x180002, 0x20000, CRC(933e68b9) SHA1(f3a39446ca77d17fdbd938bd5f718ae9d5570879) )
	ROM_LOAD32_BYTE( "945_l03d.h8", 0x180003, 0x20000, CRC(f375e87b) SHA1(6427b966795c907c8e516244872fe52217da62c4) )

	ROM_REGION( 0x0100, "proms", 0 )
	ROM_LOAD( "945l14.j28", 0x0000, 0x0100, CRC(c778c189) SHA1(847eaf379ba075c25911c6f83dd63ff390534f60) )  /* priority encoder (not used) */

	ROM_REGION( 0x80000, "k007232", 0 ) /* 007232 samples */
	ROM_LOAD( "945_a10.b15",  0x00000, 0x40000, CRC(1d083e10) SHA1(b116f133a7647ef7a6c373aff00e9622d9954b61) )
	ROM_LOAD( "945_l11a.c18", 0x40000, 0x20000, CRC(6043f4eb) SHA1(1c2e9ace1cfdde504b7b6158e3c3f54dc5ae33d4) )
	ROM_LOAD( "945_l11b.c20", 0x60000, 0x20000, CRC(89ea3baf) SHA1(8edcbaa7969185cfac48c02559826d1b8b081f3f) )
ROM_END

ROM_START( gradius3ja )
	ROM_REGION( 0x40000, "maincpu", 0 )
	ROM_LOAD16_BYTE( "945_s13.f15", 0x00000, 0x20000, CRC(70c240a2) SHA1(82dc391572e1f61b0182cb031654d71adcdd5f6e) )
	ROM_LOAD16_BYTE( "945_s12.e15", 0x00001, 0x20000, CRC(bbc300d4) SHA1(e1ca98bc591575285d7bd2d4fefdf35fed10dcb6) )

	ROM_REGION( 0x100000, "sub", 0 )
	ROM_LOAD16_BYTE( "945_m09.r17",  0x000000, 0x20000, CRC(b4a6df25) SHA1(85533cf140d28f6f81c0b49b8061bda0924a613a) )
	ROM_LOAD16_BYTE( "945_m08.n17",  0x000001, 0x20000, CRC(74e981d2) SHA1(e7b47a2da01ff73293d2100c48fdf00b33125af5) )
	ROM_LOAD16_BYTE( "945_l06b.r11", 0x040000, 0x20000, CRC(83772304) SHA1(a90c75a3de670b6ec5e0fc201876d463b4a76766) )
	ROM_LOAD16_BYTE( "945_l06a.n11", 0x040001, 0x20000, CRC(e1fd75b6) SHA1(6160d80a2f1bf550e85d6253cf521a96f5a644cc) )
	ROM_LOAD16_BYTE( "945_l07c.r15", 0x080000, 0x20000, CRC(c1e399b6) SHA1(e95bd478dd3beea0175bf9ee4cededb111c4ace1) )
	ROM_LOAD16_BYTE( "945_l07a.n15", 0x080001, 0x20000, CRC(96222d04) SHA1(b55700f683a556b0e73dbac9c7b4ce485420d21c) )
	ROM_LOAD16_BYTE( "945_l07d.r13", 0x0c0000, 0x20000, CRC(4c16d4bd) SHA1(01dcf169b78a1e495214b10181401d1920b0c924) )
	ROM_LOAD16_BYTE( "945_l07b.n13", 0x0c0001, 0x20000, CRC(5e209d01) SHA1(0efa1bbfdc7e2ba1e0bb96245e2bfe961258b446) )

	ROM_REGION( 0x10000, "audiocpu", 0 )
	ROM_LOAD( "945_m05.d9", 0x00000, 0x10000, CRC(c8c45365) SHA1(b9a7b736b52bca42c7b8c8ed64c8df73e0116158) )

	ROM_REGION( 0x200000, "k051960", 0 )   /* graphics (addressable by the main CPU) */
	ROM_LOAD32_WORD( "945_a02.l3",  0x000000, 0x80000, CRC(4dfffd74) SHA1(588210bac27448240ef08961f70b714b69cb3ffd) )
	ROM_LOAD32_WORD( "945_a01.h3",  0x000002, 0x80000, CRC(339d6dd2) SHA1(6a52b826aba92c75fc6a5926184948735dc20812) )
	ROM_LOAD32_BYTE( "945_l04a.k6", 0x100000, 0x20000, CRC(884e21ee) SHA1(ce86dd3a06775e5b1aa09db010dcb674e67828e7) )
	ROM_LOAD32_BYTE( "945_l04c.m6", 0x100001, 0x20000, CRC(45bcd921) SHA1(e51a8a71362a6fb55124aa1dce74519c0a3c6e3f) )
	ROM_LOAD32_BYTE( "945_l03a.e6", 0x100002, 0x20000, CRC(a67ef087) SHA1(fd63474f3bbde5dfc53ed4c1db25d6411a8b54d2) )
	ROM_LOAD32_BYTE( "945_l03c.h6", 0x100003, 0x20000, CRC(a56be17a) SHA1(1d387736144c30fcb5de54235331ab1ff70c356e) )
	ROM_LOAD32_BYTE( "945_l04b.k8", 0x180000, 0x20000, CRC(843bc67d) SHA1(cdf8421083f24ab27867ed5d08d8949da192b2b9) )
	ROM_LOAD32_BYTE( "945_l04d.m8", 0x180001, 0x20000, CRC(0a98d08e) SHA1(1e0ca51a2d45c01fa3f11950ddd387f41ddae691) )
	ROM_LOAD32_BYTE( "945_l03b.e8", 0x180002, 0x20000, CRC(933e68b9) SHA1(f3a39446ca77d17fdbd938bd5f718ae9d5570879) )
	ROM_LOAD32_BYTE( "945_l03d.h8", 0x180003, 0x20000, CRC(f375e87b) SHA1(6427b966795c907c8e516244872fe52217da62c4) )

	ROM_REGION( 0x0100, "proms", 0 )
	ROM_LOAD( "945l14.j28", 0x0000, 0x0100, CRC(c778c189) SHA1(847eaf379ba075c25911c6f83dd63ff390534f60) )  /* priority encoder (not used) */

	ROM_REGION( 0x80000, "k007232", 0 ) /* 007232 samples */
	ROM_LOAD( "945_a10.b15",  0x00000, 0x40000, CRC(1d083e10) SHA1(b116f133a7647ef7a6c373aff00e9622d9954b61) )
	ROM_LOAD( "945_l11a.c18", 0x40000, 0x20000, CRC(6043f4eb) SHA1(1c2e9ace1cfdde504b7b6158e3c3f54dc5ae33d4) )
	ROM_LOAD( "945_l11b.c20", 0x60000, 0x20000, CRC(89ea3baf) SHA1(8edcbaa7969185cfac48c02559826d1b8b081f3f) )
ROM_END

// Same as normal gradius3ja set in content but with some ROMs split and populated differently.
ROM_START( gradius3jas )
	ROM_REGION( 0x40000, "maincpu", 0 )
	ROM_LOAD16_BYTE( "945_s13.f15", 0x00000, 0x20000, CRC(70c240a2) SHA1(82dc391572e1f61b0182cb031654d71adcdd5f6e) )
	ROM_LOAD16_BYTE( "945_s12.e15", 0x00001, 0x20000, CRC(bbc300d4) SHA1(e1ca98bc591575285d7bd2d4fefdf35fed10dcb6) )

	ROM_REGION( 0x100000, "sub", 0 )
	ROM_LOAD16_BYTE( "945_m09.r17",  0x000000, 0x20000, CRC(b4a6df25) SHA1(85533cf140d28f6f81c0b49b8061bda0924a613a) )
	ROM_LOAD16_BYTE( "945_m08.n17",  0x000001, 0x20000, CRC(74e981d2) SHA1(e7b47a2da01ff73293d2100c48fdf00b33125af5) )
	ROM_LOAD16_BYTE( "945_l06b.r11", 0x040000, 0x20000, CRC(83772304) SHA1(a90c75a3de670b6ec5e0fc201876d463b4a76766) )
	ROM_LOAD16_BYTE( "945_l06a.n11", 0x040001, 0x20000, CRC(e1fd75b6) SHA1(6160d80a2f1bf550e85d6253cf521a96f5a644cc) )
	ROM_LOAD16_BYTE( "945_l07c.r15", 0x080000, 0x20000, CRC(c1e399b6) SHA1(e95bd478dd3beea0175bf9ee4cededb111c4ace1) )
	ROM_LOAD16_BYTE( "945_l07a.n15", 0x080001, 0x20000, CRC(96222d04) SHA1(b55700f683a556b0e73dbac9c7b4ce485420d21c) )
	ROM_LOAD16_BYTE( "945_l07d.r13", 0x0c0000, 0x20000, CRC(4c16d4bd) SHA1(01dcf169b78a1e495214b10181401d1920b0c924) )
	ROM_LOAD16_BYTE( "945_l07b.n13", 0x0c0001, 0x20000, CRC(5e209d01) SHA1(0efa1bbfdc7e2ba1e0bb96245e2bfe961258b446) )

	ROM_REGION( 0x10000, "audiocpu", 0 )
	ROM_LOAD( "945_m05.d9", 0x00000, 0x10000, CRC(c8c45365) SHA1(b9a7b736b52bca42c7b8c8ed64c8df73e0116158) )

	ROM_REGION( 0x200000, "k051960", 0 )   /* graphics (addressable by the main CPU) */
	ROM_LOAD32_BYTE( "945_a02a.k2", 0x000000, 0x20000, CRC(fbb81511) SHA1(e7988d52e323e46117f5080c469daf9b119f28a0) )
	ROM_LOAD32_BYTE( "945_a02c.m2", 0x000001, 0x20000, CRC(031b55e8) SHA1(64ed8dee60bf012df7c1ed496af1c75263c052a6) )
	ROM_LOAD32_BYTE( "945_a01a.e2", 0x000002, 0x20000, CRC(bace5abb) SHA1(b32df63294c0730f463335b1b760494389c60062) )
	ROM_LOAD32_BYTE( "945_a01c.h2", 0x000003, 0x20000, CRC(d91b29a6) SHA1(0c3027a08996f4c2b86dd88695241b21c8dffd64) )
	ROM_LOAD32_BYTE( "945_a02b.k4", 0x080000, 0x20000, CRC(c0fed4ab) SHA1(f01975b13759cae7c8dfd24f9b3f4ac960d32957) )
	ROM_LOAD32_BYTE( "945_a02d.m4", 0x080001, 0x20000, CRC(d462817c) SHA1(00137e38454e7c3548a1a9553c5ee644916b3959) )
	ROM_LOAD32_BYTE( "945_a01b.e4", 0x080002, 0x20000, CRC(b426090e) SHA1(06a671a648e3255146fe0c325d5451d4f75f08aa) )
	ROM_LOAD32_BYTE( "945_a01d.h4", 0x080003, 0x20000, CRC(3990c09a) SHA1(1f6a089c1d03fb95d4d96fecc0379bde26ee2b9d) )

	ROM_LOAD32_BYTE( "945_l04a.k6", 0x100000, 0x20000, CRC(884e21ee) SHA1(ce86dd3a06775e5b1aa09db010dcb674e67828e7) )
	ROM_LOAD32_BYTE( "945_l04c.m6", 0x100001, 0x20000, CRC(45bcd921) SHA1(e51a8a71362a6fb55124aa1dce74519c0a3c6e3f) )
	ROM_LOAD32_BYTE( "945_l03a.e6", 0x100002, 0x20000, CRC(a67ef087) SHA1(fd63474f3bbde5dfc53ed4c1db25d6411a8b54d2) )
	ROM_LOAD32_BYTE( "945_l03c.h6", 0x100003, 0x20000, CRC(a56be17a) SHA1(1d387736144c30fcb5de54235331ab1ff70c356e) )
	ROM_LOAD32_BYTE( "945_l04b.k8", 0x180000, 0x20000, CRC(843bc67d) SHA1(cdf8421083f24ab27867ed5d08d8949da192b2b9) )
	ROM_LOAD32_BYTE( "945_l04d.m8", 0x180001, 0x20000, CRC(0a98d08e) SHA1(1e0ca51a2d45c01fa3f11950ddd387f41ddae691) )
	ROM_LOAD32_BYTE( "945_l03b.e8", 0x180002, 0x20000, CRC(933e68b9) SHA1(f3a39446ca77d17fdbd938bd5f718ae9d5570879) )
	ROM_LOAD32_BYTE( "945_l03d.h8", 0x180003, 0x20000, CRC(f375e87b) SHA1(6427b966795c907c8e516244872fe52217da62c4) )

	ROM_REGION( 0x0100, "proms", 0 )
	ROM_LOAD( "945l14.j28", 0x0000, 0x0100, CRC(c778c189) SHA1(847eaf379ba075c25911c6f83dd63ff390534f60) )  /* priority encoder (not used) */

	ROM_REGION( 0x80000, "k007232", 0 ) /* 007232 samples */
	ROM_LOAD16_BYTE( "945_a10a.c14", 0x00000, 0x20000, CRC(ec717414) SHA1(8c63d5fe01d0833529fca91bc80cdbd8a04174c0) )
	ROM_LOAD16_BYTE( "945_a10b.c16", 0x00001, 0x20000, CRC(709e30e4) SHA1(27fcea720cd2498f1870c9290d30dcb3dd81d5e5) )
	ROM_LOAD( "945_l11a.c18", 0x40000, 0x20000, CRC(6043f4eb) SHA1(1c2e9ace1cfdde504b7b6158e3c3f54dc5ae33d4) )
	ROM_LOAD( "945_l11b.c20", 0x60000, 0x20000, CRC(89ea3baf) SHA1(8edcbaa7969185cfac48c02559826d1b8b081f3f) )
ROM_END

ROM_START( gradius3a )
	ROM_REGION( 0x40000, "maincpu", 0 )
	ROM_LOAD16_BYTE( "945_13.f15", 0x00000, 0x20000, CRC(9974fe6b) SHA1(c18ad8d7c93bf58d886715d8e210177cf49f220b) )
	ROM_LOAD16_BYTE( "945_12.e15", 0x00001, 0x20000, CRC(e9771b91) SHA1(c9f4610b897c13742b44b546e2bed8ee21945f61) )

	ROM_REGION( 0x100000, "sub", 0 )
	ROM_LOAD16_BYTE( "945_m09.r17",  0x000000, 0x20000, CRC(b4a6df25) SHA1(85533cf140d28f6f81c0b49b8061bda0924a613a) )
	ROM_LOAD16_BYTE( "945_m08.n17",  0x000001, 0x20000, CRC(74e981d2) SHA1(e7b47a2da01ff73293d2100c48fdf00b33125af5) )
	ROM_LOAD16_BYTE( "945_l06b.r11", 0x040000, 0x20000, CRC(83772304) SHA1(a90c75a3de670b6ec5e0fc201876d463b4a76766) )
	ROM_LOAD16_BYTE( "945_l06a.n11", 0x040001, 0x20000, CRC(e1fd75b6) SHA1(6160d80a2f1bf550e85d6253cf521a96f5a644cc) )
	ROM_LOAD16_BYTE( "945_l07c.r15", 0x080000, 0x20000, CRC(c1e399b6) SHA1(e95bd478dd3beea0175bf9ee4cededb111c4ace1) )
	ROM_LOAD16_BYTE( "945_l07a.n15", 0x080001, 0x20000, CRC(96222d04) SHA1(b55700f683a556b0e73dbac9c7b4ce485420d21c) )
	ROM_LOAD16_BYTE( "945_l07d.r13", 0x0c0000, 0x20000, CRC(4c16d4bd) SHA1(01dcf169b78a1e495214b10181401d1920b0c924) )
	ROM_LOAD16_BYTE( "945_l07b.n13", 0x0c0001, 0x20000, CRC(5e209d01) SHA1(0efa1bbfdc7e2ba1e0bb96245e2bfe961258b446) )

	ROM_REGION( 0x10000, "audiocpu", 0 )
	ROM_LOAD( "945_m05.d9", 0x00000, 0x10000, CRC(c8c45365) SHA1(b9a7b736b52bca42c7b8c8ed64c8df73e0116158) )

	ROM_REGION( 0x200000, "k051960", 0 )   /* graphics (addressable by the main CPU) */
	ROM_LOAD32_WORD( "945_a02.l3",  0x000000, 0x80000, CRC(4dfffd74) SHA1(588210bac27448240ef08961f70b714b69cb3ffd) )
	ROM_LOAD32_WORD( "945_a01.h3",  0x000002, 0x80000, CRC(339d6dd2) SHA1(6a52b826aba92c75fc6a5926184948735dc20812) )
	ROM_LOAD32_BYTE( "945_l04a.k6", 0x100000, 0x20000, CRC(884e21ee) SHA1(ce86dd3a06775e5b1aa09db010dcb674e67828e7) )
	ROM_LOAD32_BYTE( "945_l04c.m6", 0x100001, 0x20000, CRC(45bcd921) SHA1(e51a8a71362a6fb55124aa1dce74519c0a3c6e3f) )
	ROM_LOAD32_BYTE( "945_l03a.e6", 0x100002, 0x20000, CRC(a67ef087) SHA1(fd63474f3bbde5dfc53ed4c1db25d6411a8b54d2) )
	ROM_LOAD32_BYTE( "945_l03c.h6", 0x100003, 0x20000, CRC(a56be17a) SHA1(1d387736144c30fcb5de54235331ab1ff70c356e) )
	ROM_LOAD32_BYTE( "945_l04b.k8", 0x180000, 0x20000, CRC(843bc67d) SHA1(cdf8421083f24ab27867ed5d08d8949da192b2b9) )
	ROM_LOAD32_BYTE( "945_l04d.m8", 0x180001, 0x20000, CRC(0a98d08e) SHA1(1e0ca51a2d45c01fa3f11950ddd387f41ddae691) )
	ROM_LOAD32_BYTE( "945_l03b.e8", 0x180002, 0x20000, CRC(933e68b9) SHA1(f3a39446ca77d17fdbd938bd5f718ae9d5570879) )
	ROM_LOAD32_BYTE( "945_l03d.h8", 0x180003, 0x20000, CRC(f375e87b) SHA1(6427b966795c907c8e516244872fe52217da62c4) )

	ROM_REGION( 0x0100, "proms", 0 )
	ROM_LOAD( "945l14.j28", 0x0000, 0x0100, CRC(c778c189) SHA1(847eaf379ba075c25911c6f83dd63ff390534f60) )  /* priority encoder (not used) */

	ROM_REGION( 0x80000, "k007232", 0 ) /* 007232 samples */
	ROM_LOAD( "945_a10.b15",  0x00000, 0x40000, CRC(1d083e10) SHA1(b116f133a7647ef7a6c373aff00e9622d9954b61) )
	ROM_LOAD( "945_l11a.c18", 0x40000, 0x20000, CRC(6043f4eb) SHA1(1c2e9ace1cfdde504b7b6158e3c3f54dc5ae33d4) )
	ROM_LOAD( "945_l11b.c20", 0x60000, 0x20000, CRC(89ea3baf) SHA1(8edcbaa7969185cfac48c02559826d1b8b081f3f) )
ROM_END

} // anonymous namespace


GAME( 1989, gradius3,    0,        gradius3, gradius3, gradius3_state, empty_init, ROT0, "Konami", "Gradius III (World, version R)", MACHINE_SUPPORTS_SAVE )
GAME( 1989, gradius3j,   gradius3, gradius3, gradius3, gradius3_state, empty_init, ROT0, "Konami", "Gradius III: Densetsu kara Shinwa e (Japan, version 3, newer)", MACHINE_SUPPORTS_SAVE )
GAME( 1989, gradius3ja,  gradius3, gradius3, gradius3, gradius3_state, empty_init, ROT0, "Konami", "Gradius III: Densetsu kara Shinwa e (Japan, version S)", MACHINE_SUPPORTS_SAVE )
GAME( 1989, gradius3jas, gradius3, gradius3, gradius3, gradius3_state, empty_init, ROT0, "Konami", "Gradius III: Densetsu kara Shinwa e (Japan, version S, split)", MACHINE_SUPPORTS_SAVE )
GAME( 1989, gradius3a,   gradius3, gradius3, gradius3, gradius3_state, empty_init, ROT0, "Konami", "Gradius III (Asia)", MACHINE_SUPPORTS_SAVE )
