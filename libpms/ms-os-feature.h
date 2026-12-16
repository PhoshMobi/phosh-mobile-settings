/*
 * Copyright (C) 2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

#include "libpms-version.h"

#include <glib-object.h>

#if !defined(_LIBPMS_INSIDE) && !defined(LIBPMS_COMPILATION)
# error "Only <libpms.h> can be included directly."
#endif

G_BEGIN_DECLS

#define MS_TYPE_OS_FEATURE (ms_os_feature_get_type ())

PMS_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (MsOsFeature, ms_os_feature, MS, OS_FEATURE, GObject)

PMS_AVAILABLE_IN_ALL
const char          *ms_os_feature_get_name (MsOsFeature *self);
PMS_AVAILABLE_IN_ALL
const char          *ms_os_feature_get_description (MsOsFeature *self);
PMS_AVAILABLE_IN_ALL
const char * const  *ms_os_feature_get_documentation (MsOsFeature *self);
PMS_AVAILABLE_IN_ALL
gboolean             ms_os_feature_get_enabled (MsOsFeature *self);

G_END_DECLS
