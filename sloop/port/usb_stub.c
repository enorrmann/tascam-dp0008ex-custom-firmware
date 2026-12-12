/* SPDX-License-Identifier: GPL-3.0-only
 * No USB MIDI on the DP-008EX (its USB is the card reader): the rings seq.c reads from the FM-1's usb.c, empty,
 * and its MIDI out going nowhere. */
#define MQ 64u
static uint32_t midi_in_q[MQ];
static volatile uint32_t mi_w, mi_r;
static volatile uint8_t midi_in_lost;
static void midi_out_event(uint32_t ev) { (void)ev; }
