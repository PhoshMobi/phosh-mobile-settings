/*
 * Copyright (C) 2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 */

#pragma once

#include "ms-window.h"

G_BEGIN_DECLS

void       ms_cc_panels_init_all     (MsWindow   *window);
GtkWidget *ms_cc_panels_create_panel (const char *name);
void       ms_cc_panels_deactivate   (GtkWidget  *cc_panel);

G_END_DECLS
