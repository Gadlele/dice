/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors */
#pragma once
#include <netdb.h>
struct hostent *test_gethostbyname(const char *name);
#define gethostbyname test_gethostbyname
