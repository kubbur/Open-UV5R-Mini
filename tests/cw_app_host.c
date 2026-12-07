/* The MORSE app's CW RADIO screen on a virtual clock: the real cw.c and keyer.c (UV-5R-Mini-Apps/morseapp), with
 * the RF table, the contacts, the DAC and the panel as recording stand-ins. Nothing is connected to a radio.
 *
 * Ported from the owner's 1.0.15-p3 CW build's tests/paddle_host.c: release-to-arm, local practice, QSK timing at
 * every speed, the 5 ms contact filter, refusal and failure clean-up, and EXIT. tests/cw_app_host.py builds it; it
 * skips without the apps checkout (UV5R_APPS or ../UV-5R-Mini-Apps). */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "app/userapp.h"
#include "app/rf.h"
#include "driver/st7735s.h"
#include "ui/helper.h"
#include "ui/screen_main.h"
#include "ui/theme.h"
#include "cw.h"

#define PTT_A INPUT_BIT(INPUT_PTT_A)
#define PTT_B INPUT_BIT(INPUT_PTT_B)

static unsigned checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { printf("FAIL: " __VA_ARGS__); putchar('\n'); fails++; } } while (0)

uint32_t gAppsUptimeMs;
uint32_t gAppsTune;
static uint32_t now_ms;
extern const AppDef_t APP_USER;

typedef struct { uint32_t at, ms; unsigned hz; } Tone_t;
typedef struct { uint32_t at; bool on; } Edge_t;
static struct {
	uint8_t h;
	bool granted, prepared, keyed, session, overlay, overlaid;
	uint32_t freq, key_at, off_at;
	uint8_t power, mode;
	uint16_t max_ms;
	unsigned requests, prepares, ons, offs, releases, sessions, tones, cancels, closes;
	bool refuse_request, refuse_prepare, refuse_key, refuse_tone, refuse_overlay;
	const char *refuse_why;
	const char *why;
	RadioState_t state;
	Tone_t tone[64];
	Edge_t edge[256];
	unsigned n_tone, n_edge;
} R;

static struct {
	uint32_t down, tap_from, tap_to, tap_mask;
	unsigned claims, releases;
	bool claimed;
	char row[LCD_HEIGHT][64], title[24], right[24];
} I;
static struct {
	bool probing;
	uint32_t signal;
	unsigned left, top, width, pos;
	uint16_t pixels[LCD_HEIGHT][LCD_WIDTH];
} W;

static const char *rf_why(void) { return R.why; }

static uint8_t rf_request(uint32_t freq, uint8_t power, uint8_t mode, uint16_t max_ms)
{
	R.requests++;
	R.freq = freq;
	R.power = power;
	R.mode = mode;
	R.max_ms = max_ms;
	if (R.refuse_request) {
		R.why = R.refuse_why;
		return 0;
	}
	R.why = 0;
	R.granted = true;
	R.h = 1;
	return 1;
}

static bool rf_prepare(uint8_t h)
{
	if (h != 1 || !R.granted || R.refuse_prepare)
		return false;
	R.prepares++;
	R.prepared = true;
	R.state = RADIO_TX;                 /* the core's PA-off TX state: prepared, not keyed */
	return true;
}

static bool rf_key(uint8_t h, bool on)
{
	if (h != 1 || !R.granted)
		return false;
	if (on && (!R.prepared || R.refuse_key))
		return false;
	if (on) {
		R.ons++;
		R.key_at = now_ms;
		R.keyed = R.prepared = true;
		R.state = RADIO_TX;
		if (R.n_edge < 256) R.edge[R.n_edge++] = (Edge_t){ now_ms, true };
	} else {
		R.offs++;
		R.off_at = now_ms;
		R.keyed = false;
		R.state = RADIO_RX_OPEN;
		if (R.n_edge < 256) R.edge[R.n_edge++] = (Edge_t){ now_ms, false };
	}
	return true;
}

static void rf_release(uint8_t h)
{
	if (h != 1)
		return;
	R.releases++;
	R.closes++;
	R.granted = R.prepared = R.keyed = R.session = R.overlay = false;
	R.h = 0;
	R.state = RADIO_RX;
}

static bool rf_session(bool on) { R.sessions += on ? 1u : 0u; R.session = on; return true; }

static bool rf_overlay(uint8_t mode)
{
	if (mode && R.refuse_overlay)
		return false;
	R.overlay = mode != 0;
	R.why = 0;                          /* the real table sets OK after every success */
	return true;
}

static bool rf_sidetone(uint16_t hz, uint16_t ms)
{
	if (R.refuse_tone) {
		R.why = "NO LOCAL SIDETONE";
		return false;
	}
	/* app/rf.c: in transmit only while the CW path is prepared or keyed (radio.c's RADIO_Beep) */
	if (R.state == RADIO_TX && !R.prepared && !R.keyed) {
		R.why = "RADIO HELD";
		return false;
	}
	if (R.n_tone < 64) R.tone[R.n_tone++] = (Tone_t){ now_ms, ms, hz };
	R.tones++;
	return true;
}

static void rf_cancel(void) { R.cancels++; }

static const RfFeature_t RF = {
	sizeof(RfFeature_t), RF_FEATURE_REV,
	rf_request, rf_prepare, rf_key, rf_release, rf_session, rf_overlay, rf_sidetone, rf_cancel, rf_why
};

static uint32_t in_down(void)
{
	return now_ms >= I.tap_from && now_ms < I.tap_to ? I.tap_mask : I.down;
}
static uint8_t in_edges(InputEdge_t *out, uint8_t max) { (void)out; (void)max; return 0; }
static bool in_claim(uint32_t mask) { (void)mask; if (I.claimed) return false; I.claimed = true; I.claims++; return true; }
static void in_release(uint32_t mask) { (void)mask; if (I.claimed) { I.claimed = false; I.releases++; } }
static const InputFeature_t IN = { sizeof(InputFeature_t), INPUT_FEATURE_REV, in_down, in_edges, in_claim, in_release };

const void *SYS_Feature(uint16_t id, uint16_t rev)
{
	if (id == SYS_FEATURE_INPUT && rev == INPUT_FEATURE_REV)
		return &IN;
	if (id == SYS_FEATURE_RF && rev == RF_FEATURE_REV)
		return &RF;
	return 0;
}

/* the firmware calls the app's cw.c makes */
void APP_OwnSide(void) {}
char APP_Side(void) { return 'A'; }
RadioState_t RADIO_State(void) { return R.state; }
char *APPS_PutInt(char *b, int v) { return b + snprintf(b, 12, "%d", v); }
static Vfo_t vfo;
const Vfo_t *APP_Vfo(void) { return &vfo; }
bool APP_ChannelMode(void) { return false; }
bool APP_TuneFreq(uint32_t f)
{
	if (!FREQ_OK(f))
		return false;
	if (vfo.tx_freq)
		vfo.tx_freq = vfo.tx_freq - vfo.freq + f;
	vfo.freq = f;
	return true;
}
void APP_Step(int dir) { (void)dir; }
static const uint16_t steps[] = {250, 500, 625, 1000, 1250, 2000, 2500, 5000, 10000};
uint16_t RADIO_StepAt(uint8_t step) { return steps[step]; }
uint8_t RADIO_StepN(void) { return sizeof steps / sizeof steps[0]; }
void RADIO_ProbeBegin(void) { W.probing = true; }
void RADIO_ProbeEnd(void) { W.probing = false; }
uint16_t RADIO_ProbeRssi(uint32_t f, uint16_t settle_us)
{
	(void)settle_us;
	return W.probing && f == W.signal ? 200 : 50;
}
uint8_t UI_PrintPadded(const char *s, uint8_t x, uint8_t y, uint16_t fg, uint16_t bg, uint8_t w)
{
	(void)x; (void)fg; (void)bg; (void)w;
	if (y < LCD_HEIGHT) {
		snprintf(I.row[y], sizeof I.row[y], "%s", s);
	}
	return 0;
}
uint8_t UI_PrintString(const char *s, uint8_t x, uint8_t y, uint16_t fg, uint16_t bg, uint8_t scale)
{
	(void)scale;
	return UI_PrintPadded(s, x, y, fg, bg, 21);
}
void UI_TitleBar(const char *title, const char *right)
{
	snprintf(I.title, sizeof I.title, "%s", title ? title : "");
	snprintf(I.right, sizeof I.right, "%s", right ? right : "");
}
char *UI_FormatFreq(char *buf, uint32_t freq)
{
	return buf + snprintf(buf, 12, "%u.%05u", (unsigned)(freq / 100000u), (unsigned)(freq % 100000u));
}
void ST7735S_FillRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint16_t c)
{
	(void)x; (void)y; (void)w; (void)h; (void)c;
}
void ST7735S_SetWindow(uint8_t x, uint8_t y, uint8_t w, uint8_t h)
{
	(void)h;
	W.left = x;
	W.top = y;
	W.width = w;
	W.pos = 0;
}
void ST7735S_PushPixel(uint16_t color)
{
	unsigned x = W.left + W.pos % W.width, y = W.top + W.pos / W.width;
	if (x < LCD_WIDTH && y < LCD_HEIGHT)
		W.pixels[y][x] = color;
	W.pos++;
}
void ST7735S_End(void) {}

static void reset_model(void)
{
	if (CW_Active())
		CW_Close();
	memset(&R, 0, sizeof R);
	memset(&I, 0, sizeof I);
	memset(&W, 0, sizeof W);
	R.state = RADIO_RX;
	vfo = (Vfo_t){ .freq = 14552000u, .step = 4, .volume = 8 };
}

/* one app tick: the system's 2 ms while the screen keeps the fast loop */
static void tick2(void)
{
	now_ms += 2;
	gAppsUptimeMs = now_ms;
	CW_Tick(false);
}

static void run_ms(unsigned ms)
{
	while (ms) {
		tick2();
		ms -= 2;
	}
}

static void open_screen(unsigned down)
{
	reset_model();
	I.down = down;
	now_ms = 1000;
	gAppsUptimeMs = now_ms;
	CHECK(CW_Open(&IN, &RF), "the screen opens");
}

static void arm(void)
{
	I.down = 0;
	run_ms(260);
	CHECK(strstr(I.row[100], "READY") != 0, "released contacts arm: '%s'", I.row[100]);
}

/* a paddle press held for ms, then released, and the run's tail run out */
static void tap(unsigned mask, unsigned ms)
{
	unsigned at = now_ms;
	I.down = mask;
	while (now_ms - at < ms)
		tick2();
	I.down = 0;
	run_ms(400);
}

static void entry_and_local(void)
{
	open_screen(PTT_A);                     /* a contact held at entry must not key */
	run_ms(400);
	CHECK(!R.tones && !R.requests && !R.ons, "held contact at entry cannot key");
	CHECK(I.claims == 1 && I.claimed, "the screen claims both PTT contacts");
	CHECK(!strcmp(I.right, "QSK") && R.overlay, "entry opens CW receive in QSK with no transmit grant");
	arm();
	CHECK(CW_Key(KEY_2) && !R.overlay, "key 2 opens local practice");
	arm();
	CHECK(!strcmp(I.right, "LOCAL") && !strcmp(I.title, "CW RADIO"), "the screen shows local practice");
	tap(PTT_A, 12);
	CHECK(R.tones == 1 && R.tone[0].hz == 700 && R.tone[0].ms == 80, "PTT-A is a 15 WPM local dit (%u ms)",
	      R.n_tone ? R.tone[0].ms : 0);
	CHECK(R.requests == 0 && R.ons == 0 && R.prepares == 0, "local practice never touches the radio");

	open_screen(0);
	(void)CW_Key(KEY_2);
	arm();
	/* the 5 ms filter: 4 ms is not a press, 8 ms is (the first sample is up to a 2 ms tick late) */
	I.down = PTT_A; run_ms(4); I.down = 0; run_ms(300);
	CHECK(R.tones == 0, "under 5 ms of contact is noise");
	I.down = PTT_A; run_ms(8); I.down = 0; run_ms(300);
	CHECK(R.tones == 1 && R.tone[0].ms == 80, "5 ms of contact is a dit");
	I.down = PTT_B; run_ms(8); I.down = 0; run_ms(300);
	CHECK(R.tones == 2 && R.tone[1].ms == 240, "PTT-B is a dah");
	puts("ok   direct QSK, release to arm, local practice and the 5 ms contact filter");
}

static void cw_and_qsk(void)
{
	open_screen(0);
	CHECK(CW_Key(KEY_1), "'1' selects CW");
	CHECK(R.overlay && R.requests == 0, "CW starts listening immediately and requests no transmit grant while idle");
	arm();
	CHECK(!strcmp(I.right, "QSK"), "CW announces QSK");

	tap(PTT_A, 10);
	CHECK(R.requests == 1 && R.freq == 14552000u && R.power == RF_POWER_CALIBRATED && R.mode == RF_MODE_CW &&
	      R.max_ms == 60000u, "the run's request is the channel's frequency, power and CW");
	CHECK(R.overlay && R.sessions == 1, "the run uses the USB overlay and the 2 ms session");
	CHECK(R.ons == 1 && R.offs == 1, "one dit keys once (%u/%u)", R.ons, R.offs);
	CHECK(R.prepares >= 1 && R.tone[0].hz == 700, "a mark prepares and sidetones");
	CHECK(R.off_at - R.key_at == 80, "the mark is a full 80 ms dit (%u)", R.off_at - R.key_at);
	CHECK(R.releases == 1 && !R.session && R.overlay, "the run gives back the transmit grant and keeps CW receive open");
	CHECK(R.edge[0].on && !R.edge[1].on, "the carrier edges are on then off");

	/* held dit: repeated dits, each prepared again in the gap */
	R.ons = R.offs = 0;
	I.down = PTT_A; run_ms(500); I.down = 0; run_ms(400);
	CHECK(R.ons >= 4 && R.offs >= 4, "a held paddle repeats (%u dits)", R.ons);
	CHECK(R.prepares >= R.ons, "every mark is prepared again (%u prepares, %u marks)", R.prepares, R.ons);
	for (unsigned i = 1; i < R.n_edge; i++)
		CHECK((int32_t)(R.edge[i].at - R.edge[i - 1].at) >= 80 ||
		      (i & 1u) == 0, "no mark or gap is shortened (%u)", R.edge[i].at - R.edge[i - 1].at);
	CHECK(R.releases == 2, "each run releases the radio");

	/* speed: 4/6 clamp, 7 flips A/B, 8 reverses the paddles */
	for (unsigned i = 0; i < 60; i++)
		(void)CW_Key(KEY_6);
	CW_Draw();
	CHECK(!strncmp(I.row[52], "40 WPM", 6) && strstr(I.row[52], "IAMBIC A"), "speed tops out at 40 WPM: '%s'",
	      I.row[52]);
	CHECK(CW_Key(KEY_7), "'7' flips the keyer mode");
	CW_Draw();
	CHECK(strstr(I.row[52], "IAMBIC B") != 0, "the screen shows iambic B");
	CHECK(CW_Key(KEY_8), "'8' reverses the paddles");
	CW_Draw();
	CHECK(strstr(I.row[40], "PTT-A DAH") != 0, "the screen shows the reversed paddles");
	for (unsigned i = 0; i < 60; i++)
		(void)CW_Key(KEY_4);
	CW_Draw();
	CHECK(!strncmp(I.row[52], "5 WPM", 5), "speed bottoms out at 5 WPM: '%s'", I.row[52]);
	for (unsigned i = 0; i < 10; i++)
		(void)CW_Key(KEY_6);
	arm();
	{
		unsigned before = R.tones;
		I.down = PTT_B; run_ms(8); I.down = 0; run_ms(400);   /* PTT-B reversed: a dit */
		CHECK(R.tones == before + 1 && R.tone[before].ms == 80, "reverse: PTT-B is the dit");
	}
	CHECK(!CW_Key(KEY_5), "the legacy CW RADIO submenu key no longer acts");
	CHECK(CW_Key(KEY_2) && !R.overlay, "LOCAL restores the ordinary receiver");
	arm();
	CHECK(!strcmp(I.right, "LOCAL"), "switching back to LOCAL redraws the title");
	puts("ok   CW grant, QSK marks and gaps, speed/mode/reverse keys");
}

static void faults(void)
{
	open_screen(0);
	R.refuse_request = true;
	R.refuse_why = "SERIAL WAIT";
	CHECK(CW_Key(KEY_1), "'1' is the screen's even when the radio will refuse");
	arm();
	I.down = PTT_A;                     /* the press takes the request, which is refused */
	run_ms(10);
	CW_Draw();
	CHECK(R.requests == 1 && !R.session && R.overlay, "a refused request keeps CW receive without a transmit session");
	CHECK(strcmp(I.row[100], "SERIAL WAIT") == 0, "the refusal is shown: '%s'", I.row[100]);
	CHECK(strcmp(I.row[118], "EXIT BACK") == 0, "a cable wait is not a fault: no reset needed");
	CHECK(!R.ons && !R.tones, "a refused grant cannot key");
	/* Unqualified cable bytes pass by themselves: released, it arms again and the next mark asks once more. */
	I.down = 0;
	run_ms(400);
	R.refuse_request = false;
	arm();
	tap(PTT_A, 10);
	CHECK(R.requests == 2 && R.ons == 1, "SERIAL WAIT clears after both paddles are released (%u/%u)", R.requests, R.ons);

	/* A confirmed cable session does not: the screen waits for 1 or 2. */
	open_screen(0);
	R.refuse_request = true;
	R.refuse_why = "CABLE ACTIVE";
	(void)CW_Key(KEY_1);
	arm();
	tap(PTT_A, 10);
	CHECK(R.requests == 1 && !R.ons, "a confirmed cable session refuses");
	CW_Draw();
	CHECK(strstr(I.row[118], "1/2/3 RESET") != 0, "a confirmed session is a fault, with how to reset: '%s'", I.row[118]);
	tap(PTT_A, 10);
	CHECK(R.requests == 1, "and stays refused until acknowledged (%u)", R.requests);
	R.refuse_request = false;

	open_screen(0);
	(void)CW_Key(KEY_1);
	R.refuse_tone = true;
	arm();
	tap(PTT_A, 10);
	CHECK(!R.ons && R.releases == 1 && !R.session && R.overlay, "a sidetone failure returns to listening with no transmit grant");
	CW_Draw();
	CHECK(strcmp(I.row[100], "NO LOCAL SIDETONE") == 0, "a tone failure stops the run: '%s'", I.row[100]);

	open_screen(0);
	(void)CW_Key(KEY_1);
	R.refuse_key = true;
	arm();
	tap(PTT_A, 10);
	CHECK(R.ons == 0 && R.cancels > 0, "a failed key cancels the sidetone");
	CHECK(!R.keyed && R.state != RADIO_TX, "a failed key leaves the radio receiving");

	/* a key the radio takes away: the core's TOT */
	open_screen(0);
	(void)CW_Key(KEY_1);
	arm();
	I.down = PTT_A; run_ms(10);
	R.state = RADIO_RX;                 /* the core ended it under us */
	run_ms(4);
	CW_Draw();
	CHECK(strcmp(I.row[100], "TX ENDED") == 0, "a transmission the core ended is noticed: '%s'", I.row[100]);
	I.down = 0; run_ms(400);
	CHECK(!R.keyed && R.releases >= 1, "the stale grant is released");
	puts("ok   refused grant, missing sidetone, failed key and a transmission the core ended");
}

static void exit_and_reentry(void)
{
	open_screen(0);
	(void)CW_Key(KEY_1);
	arm();
	I.down = PTT_A; run_ms(10);            /* leaving mid-mark */
	CHECK(CW_Key(KEY_ACT_EXIT), "EXIT is the screen's");
	CHECK(!CW_Active() && !R.keyed && !R.overlay && !R.session && R.releases >= 1, "EXIT leaves receiving");
	CHECK(I.releases == 1 && !I.claimed, "EXIT gives the PTT contacts back");
	R.state = RADIO_RX;
	CHECK(CW_Open(&IN, &RF), "the screen opens again");
	CHECK(I.claims == 2 && I.claimed, "and claims the contacts again");
	CW_Close();
	puts("ok   EXIT mid-mark, the contacts back, and a second entry");
}

static void tuning_and_waterfall(void)
{
	const uint32_t receive = 14552000u, transmit = 14512000u;

	reset_model();
	now_ms = gAppsUptimeMs = 1000;
	vfo.tx_freq = transmit;
	APP_USER.enter();
	(void)APP_USER.tick(true);
	CHECK(CW_Active() && R.overlay && !strcmp(I.right, "QSK"), "MORSE opens straight into CW receive");
	CHECK(!strcmp(I.row[16], "RX A 145.52000") && !strcmp(I.row[28], "TX A 145.12000"),
	      "shows both split frequencies: '%s' '%s'", I.row[16], I.row[28]);
	(void)APP_USER.key(KEY_ACT_UP);
	CHECK(vfo.freq == receive + 10u && vfo.tx_freq == transmit + 10u && R.overlay,
	      "UP tunes 100 Hz and keeps the split");
	(void)APP_USER.key(KEY_ACT_DOWN);
	CHECK(vfo.freq == receive && vfo.tx_freq == transmit, "DOWN returns to the previous frequency");

	(void)APP_USER.key(KEY_3);
	tap(PTT_A | PTT_B, 320);
	CHECK(R.overlay && !R.requests && !R.tones && !strcmp(I.right, "RX ONLY"),
	      "RX ONLY listens with both PTT buttons inhibited");
	(void)APP_USER.key(KEY_1);
	arm();
	W.signal = receive;
	CHECK(APP_USER.key(KEY_STAR) == APPS_STAY && W.probing && !R.overlay, "waterfall owns receive");
	run_ms(44);
	CHECK(W.pixels[24][64], "signal in the middle of the newest waterfall row");
	(void)APP_USER.key(KEY_ACT_UP);
	CHECK(W.pixels[24][32] && !W.pixels[24][64] && !W.pixels[24][120],
	      "pan up shifts the signal left and blanks exposed bins");
	(void)APP_USER.key(KEY_ACT_DOWN);
	CHECK(W.pixels[24][64] && !W.pixels[24][0], "pan down shifts the signal right");
	I.down = PTT_A;
	run_ms(100);
	CHECK(!R.requests && !R.tones, "waterfall cannot key the radio");
	(void)APP_USER.key(KEY_6);
	CHECK(APP_USER.key(KEY_ACT_MENU) == APPS_STAY && !W.probing && R.overlay,
	      "choosing the marker returns to QSK receive");
	CHECK(vfo.freq == receive + steps[4] && vfo.tx_freq == transmit + steps[4],
	      "CW receives at the selected marker and the split is retained");
	run_ms(400);
	CHECK(!R.requests, "a PTT held across marker selection cannot key");
	arm();
	tap(PTT_B, 10);
	CHECK(R.requests == 1 && R.freq == transmit + steps[4], "send uses the displayed split TX frequency");
	(void)APP_USER.key(KEY_STAR);
	CHECK(APP_USER.key(KEY_ACT_EXIT) == APPS_STAY && !W.probing && R.overlay &&
	      vfo.freq == receive + steps[4], "waterfall EXIT returns to CW without retuning");
	CHECK(APP_USER.key(KEY_ACT_EXIT) == APPS_EXIT && !R.overlay && !I.claimed,
	      "one EXIT leaves MORSE and returns the controls");
	puts("ok   direct app entry, split tuning, RX ONLY, waterfall panning, pick/cancel and exits");
}

static void timing_recovery(void)
{
	open_screen(0);
	arm();
	I.down = PTT_A;
	run_ms(10);
	CHECK(R.ons == 1 && R.keyed, "a held dit starts");
	now_ms += 18;
	gAppsUptimeMs = now_ms;
	CW_Tick(false);
	CHECK(R.keyed && !R.offs, "an 18 ms service tick inside the mark is harmless");

	now_ms += 100;
	gAppsUptimeMs = now_ms;
	CW_Tick(false);
	CHECK(!R.keyed && R.offs == 1 && R.overlay && R.requests == 1,
	      "missed edge cuts the carrier and retains the guarded session");
	run_ms(78);
	CHECK(R.ons == 1, "one full dit in receive after a missed edge");
	run_ms(2);
	CHECK(R.ons == 2 && R.requests == 1, "held input resumes without an acknowledgement or a new grant");
	I.down = 0;
	run_ms(400);
	CHECK(R.offs == 2 && !R.keyed && !R.session && R.overlay && !strstr(I.row[100], "TIMING"),
	      "the resumed run ends normally in CW receive");
	puts("ok   in-deadline service delay and silent missed-edge recovery");
}

int main(void)
{
	entry_and_local();
	cw_and_qsk();
	faults();
	exit_and_reentry();
	tuning_and_waterfall();
	timing_recovery();
	printf("%u CW screen checks, %u failures\n", checks, fails);
	return fails != 0;
}
