/*
 * Copyright (C) 2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

#include "ms-os-feature.h"

G_BEGIN_DECLS

MsOsFeature *ms_os_feature_new (const char         *name,
                                const char         *description,
                                const char * const *documentation,
                                gboolean            enabled);

G_END_DECLS
