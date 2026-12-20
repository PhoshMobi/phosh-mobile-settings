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

#include <glib/gi18n.h>

enum {
  PROP_0,
  PROP_KEYWORDS,
  PROP_ENABLED,
  PROP_NEEDS_ATTENTION,
  PROP_CONTENT,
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
  GtkStringList   *keywords;
  gboolean         enabled;
  gboolean         needs_attention;
  AdwToastOverlay *toast_overlay;
} MsPanelPrivate;

G_DEFINE_TYPE_WITH_PRIVATE (MsPanel, ms_panel, ADW_TYPE_BIN)


static void
on_clipboard_copy_action_activated (GtkWidget *widget, const char *action_name, GVariant *target)
{
  MsPanel *self = MS_PANEL (widget);
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);
  GdkClipboard *clipboard =  gdk_display_get_clipboard (gdk_display_get_default ());
  const char *text = g_variant_get_string (target, NULL);

  g_debug ("Copying '%s' to clipboard", text);

  gdk_clipboard_set_text (clipboard, text);

  if (priv->toast_overlay)
    adw_toast_overlay_add_toast (priv->toast_overlay, adw_toast_new (_("Copied to clipboard")));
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
  case PROP_NEEDS_ATTENTION:
    ms_panel_set_needs_attention (self, g_value_get_boolean (value));
    break;
  case PROP_CONTENT:
    ms_panel_set_content (self, g_value_get_object (value));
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
  case PROP_NEEDS_ATTENTION:
    g_value_set_boolean (value, ms_panel_get_needs_attention (self));
    break;
  case PROP_CONTENT:
    g_value_set_object (value, ms_panel_get_content (self));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
ms_panel_dispose (GObject *object)
{
  MsPanel *self = MS_PANEL (object);
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  g_clear_weak_pointer (&priv->toast_overlay);

  G_OBJECT_CLASS (ms_panel_parent_class)->dispose (object);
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
  object_class->dispose = ms_panel_dispose;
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
  /**
   * MsPanel:needs-attention:
   *
   * Whether this panel needs the user's attention
   */
  props[PROP_NEEDS_ATTENTION] =
    g_param_spec_boolean ("needs-attention", "", "",
                          FALSE,
                          G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);
  /**
   * MsPanel:content:
   *
   * The content widget. Inserting a content child will automatically insert
   * a toast overlay too.
   */
  props[PROP_CONTENT] =
    g_param_spec_object ("content", "", "",
                         GTK_TYPE_WIDGET,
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

void
ms_panel_set_needs_attention (MsPanel *self, gboolean needs_attention)
{
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  g_return_if_fail (MS_IS_PANEL (self));

  if (priv->needs_attention == needs_attention)
    return;

  priv->needs_attention = needs_attention;
  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_NEEDS_ATTENTION]);
}


gboolean
ms_panel_get_needs_attention (MsPanel *self)
{
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  g_return_val_if_fail (MS_IS_PANEL (self), FALSE);

  return priv->needs_attention;
}

void
ms_panel_set_content (MsPanel *self, GtkWidget *content)
{
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);
  GtkWidget *child;

  g_return_if_fail (MS_IS_PANEL (self));

  if (priv->toast_overlay == NULL) {
    GtkWidget *toast_overlay = adw_toast_overlay_new ();

    /* Ownded by AdwBin */
    g_set_weak_pointer (&priv->toast_overlay, ADW_TOAST_OVERLAY (toast_overlay));
    adw_bin_set_child (ADW_BIN (self), toast_overlay);
  }

  child = ms_panel_get_content (self);
  if (child == content)
    return;

  adw_toast_overlay_set_child (priv->toast_overlay, content);
  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_CONTENT]);
}


GtkWidget *
ms_panel_get_content (MsPanel *self)
{
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  g_return_val_if_fail (MS_IS_PANEL (self), NULL);

  if (priv->toast_overlay == NULL)
    return NULL;

  return adw_toast_overlay_get_child (priv->toast_overlay);
}


void
ms_panel_add_toast (MsPanel *self, AdwToast *toast)
{
  MsPanelPrivate *priv = ms_panel_get_instance_private (self);

  g_return_if_fail (MS_IS_PANEL (self));
  g_return_if_fail (ADW_IS_TOAST_OVERLAY (priv->toast_overlay));

  adw_toast_overlay_add_toast (priv->toast_overlay, toast);
}
