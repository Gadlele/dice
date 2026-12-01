/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
/* tests/net_test.c's stand-in for lwIP's sockets: Linux's, with the connection made through an HTTP proxy's CONNECT
 * (the test's network) to the host the stand-in gethostbyname was last asked for */
#pragma once
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#define closesocket close
#define sin_len sin_zero[0]               /* (lwIP's sockaddr_in has a length; Linux's does not) */
int test_connect(int s, const struct sockaddr *a, socklen_t n);
#define connect test_connect
