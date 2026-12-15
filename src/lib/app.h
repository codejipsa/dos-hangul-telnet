/*
   Copyright 2026 코드집사 (codejipsa)
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

/* start-up, messages and connection helpers shared by the programs */

#ifndef CODETCP_APP_H
#define CODETCP_APP_H

#include "net.h"

#define CODETCP_VERSION "0.1.1"
#define APP_CREDIT      "(c) 2026 codejipsa  github.com/codejipsa"

extern volatile int app_break;  /* set by Ctrl-C / Ctrl-Break */

int  app_net(int need_ip);      /* driver + address; prints the reason and returns -1 on failure */
void msg(const char *fmt, ...);
const char *tcp_err_text(int e);
int  app_connect(const char *host, u16 port, u8 *ip_out);
int  app_wait_closed(int s, int secs);
void ip_str(char *buf, const u8 *ip);

/* BIOS keyboard, bypasses DOS Ctrl-C handling */
int  key_ready(void);
int  key_read(void);            /* ASCII in low byte, scan code in high byte */

#endif
