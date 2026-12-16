/*
 * Copyright (C) 2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 */

#define G_LOG_DOMAIN "ms-os-feature"

#include "mobile-settings-config.h"

#include "ms-os-feature-priv.h"

/**
 * MsOsFeature:
 *
 * An optional feature of the host OS that can be enabled
 */

enum {
  PROP_0,
  PROP_NAME,
  PROP_DESCRIPTION,
  PROP_DOCUMENTATION,
  PROP_ENABLED,
  LAST_PROP
};
static GParamSpec *props[LAST_PROP];

struct _MsOsFeature {
  GObject  parent;

  char    *name;
  char    *description;
  GStrv    documentation;
  gboolean enabled;
};
G_DEFINE_TYPE (MsOsFeature, ms_os_feature, G_TYPE_OBJECT)


static void
ms_os_feature_set_property (GObject      *object,
                            guint         property_id,
                            const GValue *value,
                            GParamSpec   *pspec)
{
  MsOsFeature *self = MS_OS_FEATURE (object);

  switch (property_id) {
  case PROP_NAME:
    self->name = g_value_dup_string (value);
    break;
  case PROP_DESCRIPTION:
    self->description = g_value_dup_string (value);
    break;
  case PROP_DOCUMENTATION:
    self->documentation = g_value_dup_boxed (value);
    break;
  case PROP_ENABLED:
    self->enabled = g_value_get_boolean (value);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
ms_os_feature_get_property (GObject    *object,
                            guint       property_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
  MsOsFeature *self = MS_OS_FEATURE (object);

  switch (property_id) {
  case PROP_NAME:
    g_value_set_string (value, self->name);
    break;
  case PROP_DESCRIPTION:
    g_value_set_string (value, self->description);
    break;
  case PROP_DOCUMENTATION:
    g_value_set_boxed (value, self->documentation);
    break;
  case PROP_ENABLED:
    g_value_set_boolean (value, self->enabled);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
ms_os_feature_finalize (GObject *object)
{
  MsOsFeature *self = MS_OS_FEATURE (object);

  g_free (self->name);
  g_free (self->description);
  g_strfreev (self->documentation);

  G_OBJECT_CLASS (ms_os_feature_parent_class)->finalize (object);
}


static void
ms_os_feature_class_init (MsOsFeatureClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->get_property = ms_os_feature_get_property;
  object_class->set_property = ms_os_feature_set_property;
  object_class->finalize = ms_os_feature_finalize;

  /**
   * MsOsFeature:name:
   *
   * The feature's name
   */
  props[PROP_NAME] =
    g_param_spec_string ("name", "", "",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
  /**
   * MsOsFeature:description:
   *
   * A description of the feature. Might be empty.
   */
  props[PROP_DESCRIPTION] =
    g_param_spec_string ("description", "", "",
                         NULL,
                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
  /**
   * MsOsFeature:documentation:
   *
   * URIs pointing to documentation. Might be empty.
   */
  props[PROP_DOCUMENTATION] =
    g_param_spec_boxed ("documentation", "", "",
                        G_TYPE_STRV,
                        G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
  /**
   * MsOsFeature:enabled:
   *
   * Whether the feature is enabled
   */
  props[PROP_ENABLED] =
    g_param_spec_boolean ("enabled", "", "",
                          FALSE,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, LAST_PROP, props);
}


static void
ms_os_feature_init (MsOsFeature *self)
{
}


MsOsFeature *
ms_os_feature_new (const char         *name,
                   const char         *description,
                   const char * const *documentation,
                   gboolean            enabled)
{
  return g_object_new (MS_TYPE_OS_FEATURE,
                       "name", name,
                       "description", description,
                       "documentation", documentation,
                       "enabled", enabled,
                       NULL);
}


const char *
ms_os_feature_get_name (MsOsFeature *self)
{
  g_return_val_if_fail (MS_IS_OS_FEATURE (self), NULL);

  return self->name;
}


const char *
ms_os_feature_get_description (MsOsFeature *self)
{
  g_return_val_if_fail (MS_IS_OS_FEATURE (self), NULL);

  return self->description;
}

/**
 * ms_os_feature_get_documentation:
 * @self: The feature
 *
 * Get URIs pointing to the feature's documentation.
 *
 * Returns:(transfer none)(nullable): The URIs
 */
const char * const *
ms_os_feature_get_documentation (MsOsFeature *self)
{
  g_return_val_if_fail (MS_IS_OS_FEATURE (self), NULL);

  return (const char * const *)self->documentation;
}


gboolean
ms_os_feature_get_enabled (MsOsFeature *self)
{
  g_return_val_if_fail (MS_IS_OS_FEATURE (self), FALSE);

  return self->enabled;
}
