/* SPDX-License-Identifier: MIT
 * usbprobe: the kernel's own costs on the chip (rtbench.c), /RTBENCH.TXT. */
#ifndef RTBENCH_H
#define RTBENCH_H
typedef void (*rtb_out_fn)(const char *line);
void rtbench_run(rtb_out_fn out);
#endif
