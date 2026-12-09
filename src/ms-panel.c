/*
 * Copyright (C) 2025 The Phosh Developers
 *               2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Author: Rudra Pratap Singh <rudrasingh900@gmail.com>
 */

#define G_LOG_DOMAIN "ms-panel"

#include "ms-panel.h"
#include "ms-util.h"

enum {
  PROP_0,
  PROP_KEYWORDS,
  PROP_ENABLED,
  PROP_LAST_PROP
};
static GParamSpec *props[PROP_LAST_PROP];

/**
 * MsPanel:
 *
 * Base class for standard panels. Panel implementations need to derive
 * from this class.
 */
typedef struct {
  GtkStringList *keywords;
  gboolean       enabled;
} MsPanelPrivate;

G_DEFINE_TYPE_WITH_PRIVATE (MsPanel, ms_panel, ADW_TYPE_BIN)


static void
on_clipboard_copy_action_activated (GtkWidget *widget, const char *action_name, GVariant *target)
{
  GdkClipboard *clipboard =  gdk_display_get_clipboard (gdk_display_get_default());
  const char *text = g_variant_get_string (target, NULL);

  g_debug ("Copying '%s' to clipboard", text);

  gdk_clipboard_set_text (clipboard, text);
}


static void
ms_panel_set_property (GObject      *object,
                       guint         property_id,
                       const GValue *value,
                       GParamSpec   *pspec)
{
  MsPanel *self = MS_PANEL (object);

  switch (property_id) {
  case PROP_KEYWORDS:
    ms_panel_set_keywords (self, g_value_get_object (value));
    break;
  case PROP_ENABLED:
    ms_panel_set_enabled (self, g_value_get_boolean (value));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
ms_panel_get_property (GObject    *object,
                       guint       property_id,
                       GValue     *value,
                       GParamSpec *pspec)
{
  MsPanel *self = MS_PANEL (object);
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  switch (property_id) {
  case PROP_KEYWORDS:
    g_value_set_object (value, priv->keywords);
    break;
  case PROP_ENABLED:
    g_value_set_boolean (value, ms_panel_get_enabled (self));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
ms_panel_finalize (GObject *object)
{
  MsPanel *self = MS_PANEL (object);
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  g_clear_object (&priv->keywords);

  G_OBJECT_CLASS (ms_panel_parent_class)->finalize (object);
}


static void
ms_panel_class_init (MsPanelClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->set_property = ms_panel_set_property;
  object_class->get_property = ms_panel_get_property;
  object_class->finalize = ms_panel_finalize;

  /**
   * MsPanel:keywords:
   *
   * The string keyword(s) associated with the panel.
   */
  props[PROP_KEYWORDS] =
    g_param_spec_object ("keywords", "", "",
                         GTK_TYPE_STRING_LIST,
                         G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);
  /**
   * MsPanel:enabled:
   *
   * Whether the panel is currently enabled
   */
  props[PROP_ENABLED] =
    g_param_spec_boolean ("enabled", "", "",
                          TRUE,
                          G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, PROP_LAST_PROP, props);

  gtk_widget_class_install_action (widget_class,
                                   "panel.clipboard-copy",
                                   "s",
                                   on_clipboard_copy_action_activated);
}


static void
ms_panel_init (MsPanel *self)
{
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  priv->enabled = TRUE;
}


GtkStringList *
ms_panel_get_keywords (MsPanel *self)
{
  MsPanelPrivate *priv;

  g_return_val_if_fail (MS_IS_PANEL (self), NULL);

  priv = ms_panel_get_instance_private (self);

  return priv->keywords;
}


void
ms_panel_set_keywords (MsPanel *self, GtkStringList *keywords)
{
  MsPanelPrivate *priv;

  g_return_if_fail (MS_IS_PANEL (self));
  g_return_if_fail (GTK_IS_STRING_LIST (keywords));

  priv = ms_panel_get_instance_private (self);

  if (priv->keywords == keywords)
    return;

  g_clear_object (&priv->keywords);
  priv->keywords = ms_get_casefolded_string_list (keywords);

  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_KEYWORDS]);
}


gboolean
ms_panel_handle_options (MsPanel *self, GVariant *params)
{
  MsPanelClass *klass;

  g_return_val_if_fail (MS_IS_PANEL (self), FALSE);

  klass = MS_PANEL_GET_CLASS (self);

  if (klass->handle_options == NULL)
    return TRUE;

  return klass->handle_options (self, params);
}


void
ms_panel_set_enabled (MsPanel *self, gboolean enabled)
{
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  g_return_if_fail (MS_IS_PANEL (self));

  if (priv->enabled == enabled)
    return;

  priv->enabled = enabled;
  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_ENABLED]);
}


gboolean
ms_panel_get_enabled (MsPanel *self)
{
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  g_return_val_if_fail (MS_IS_PANEL (self), TRUE);

  return priv->enabled;
}
