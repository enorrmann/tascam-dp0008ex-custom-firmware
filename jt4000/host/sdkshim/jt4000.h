/* host stand-in for the SDK's jt4000.h: every call a no-op (the examples'
 * DSP is what the tests compare); jt_filter is kept for them to read */
#ifndef JT4000_H
#define JT4000_H
#include <stdint.h>
#include <stdbool.h>
#define JT_SAMPLE_RATE 32000
#define JT_AUDIO_BLOCK 64
#define JT_KEYBOARD_KEYS 16
#define JT_KEYBOARD_BIT(k) (0x8000u >> (k))
#define JT_ADC_CUTOFF 0
#define JT_ADC_RESONANCE 1
#define JT_ADC_KEYBOARD 2
#define JT_POTS 3
#define JT_OLED_W 128
#define JT_OLED_H 32
#define JT_BOARD_MICRO 0
#define JT_BOARD_M 1
#define JT_STORE_SIZE 0x6000
#define JT_TAG(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
#define JT_LED_OSC 0x01
#define JT_LED_LFO 0x02
#define JT_LED_FILTER 0x04
#define JT_LED_AMP 0x08
#define JT_LED_ARP 0x10
#define JT_LED_SETTINGS 0x20
#define JT_KEY_LFO 0x01
#define JT_KEY_FILTER 0x02
#define JT_KEY_AMP 0x04
#define JT_KEY_ARP 0x08
#define JT_KEY_SELECT 0x20
#define JT_MIDI_SOCKET 0x10
typedef void (*jt_audio_fn)(int16_t *out, int n);
extern uint16_t sdk_cut, sdk_res;
static inline void jt_filter(uint16_t c, uint16_t r) { sdk_cut = c; sdk_res = r; }
static inline void jt_init(void) {}
static inline void jt_delay_ms(uint32_t ms) { (void)ms; }
static inline void jt_reset(void) {}
static inline int jt_board(void) { return 0; }
static inline bool jt_button_osc(void) { return false; }
static inline bool jt_button_settings(void) { return false; }
static inline void jt_poll_escape(void) {}
static inline void jt_oled_clear(void) {}
static inline void jt_oled_pixel(int x, int y, bool on) { (void)x; (void)y; (void)on; }
static inline void jt_oled_text(int x, int y, const char *s) { (void)x; (void)y; (void)s; }
static inline void jt_oled_flush(void) {}
static inline bool jt_oled_get(int x, int y) { (void)x; (void)y; return false; }
static inline void jt_oled_line(int a, int b, int c, int d, bool on) { (void)a; (void)b; (void)c; (void)d; (void)on; }
static inline void jt_oled_text_big(int x, int y, const char *s, int z) { (void)x; (void)y; (void)s; (void)z; }
static inline void jt_oled_invert(bool on) { (void)on; }
static inline bool jt_store_read(uint16_t at, void *d, int n) { (void)at; (void)d; (void)n; return false; }
static inline bool jt_store_write(uint16_t at, const void *d, int n) { (void)at; (void)d; (void)n; return false; }
static inline bool jt_store_save(uint16_t at, uint32_t t, const void *d, int n) { (void)at; (void)t; (void)d; (void)n; return false; }
static inline bool jt_store_load(uint16_t at, uint32_t t, void *d, int n) { (void)at; (void)t; (void)d; (void)n; return false; }
static inline void jt_leds(uint8_t m) { (void)m; }
static inline void jt_leds_raw(uint8_t a, uint8_t b) { (void)a; (void)b; }
static inline uint8_t jt_keys_raw(uint8_t out[6]) { if (out) for (int i = 0; i < 6; i++) out[i] = 0; return 0; }
static inline uint16_t jt_pot(int n) { (void)n; return 0; }
static inline uint16_t jt_keyboard(void) { return 0; }
static inline int jt_keyboard_lowest(uint16_t b) { for (int k = 0; k < 16; k++) if (b & JT_KEYBOARD_BIT(k)) return k; return -1; }
static inline void jt_audio_init(jt_audio_fn f) { (void)f; }
static inline void jt_irq_off(void) {}
static inline void jt_irq_on(void) {}
static inline int32_t jt_encoder(void) { return 0; }
static inline void jt_usb_init(void) {}
static inline bool jt_midi_get(uint8_t ev[4]) { (void)ev; return false; }
static inline void jt_midi_socket_init(void) {}
static inline void jt_midi_send(uint8_t a, uint8_t b, uint8_t c) { (void)a; (void)b; (void)c; }
static inline void jt_midi_send_sysex(const uint8_t *m, int n) { (void)m; (void)n; }
#endif
