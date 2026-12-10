/*
 * Copyright (C) 2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 */

#include "mobile-settings-config.h"

#include "ms-about-panel.h"

#include "gmobile.h"

#define SERIAL_NUMBER_DT_FILE "/sys/firmware/devicetree/base/serial-number"
#define KERNEL_CMDLINE_FILE "/proc/cmdline"
#define ANDROID_SERIAL_PARAM "androidboot.serialno="

struct _MsAboutPanel {
  MsPanel         parent;

  AdwBottomSheet *sensitive_sheet;
  AdwActionRow   *device_row;
  AdwActionRow   *image_row;
  AdwActionRow   *os_row;
  AdwActionRow   *version_row;
  AdwActionRow   *serial_number_row;
  GtkButton      *sensitive_info_button;
  GtkPicture     *logo;
};

G_DEFINE_TYPE (MsAboutPanel, ms_about_panel, MS_TYPE_PANEL)


static char *
ms_about_panel_get_os_info (void)
{
  g_autofree char *os_name = NULL;
  g_autofree char *os_version = NULL;
  g_autofree char *os_pretty = NULL;

  os_pretty = g_get_os_info (G_OS_INFO_KEY_PRETTY_NAME);
  if (os_pretty)
    return g_steal_pointer (&os_pretty);

  os_name = g_get_os_info (G_OS_INFO_KEY_NAME);
  os_version = g_get_os_info (G_OS_INFO_KEY_VERSION_ID);
  if (os_name && os_version)
    return g_strdup_printf ("%s %s", os_name, os_version);

  return NULL;
}


static char *
ms_about_panel_get_image_info (void)
{
  g_autofree char *image_version = NULL;

  /* Meant for immutable images so we don't care about the OS version */
  image_version = g_get_os_info ("IMAGE_VERSION");
  if (image_version)
    return g_steal_pointer (&image_version);

  return NULL;
}


static char *
ms_about_panel_get_device_info (void)
{
  g_auto (GStrv) compatibles = gm_device_tree_get_compatibles (NULL, NULL);
  g_autoptr (GmDeviceInfo) info = NULL;
  const char *name;
  GmDisplayPanel *panel;

  if (gm_strv_is_null_or_empty (compatibles))
    return NULL;

  info = gm_device_info_new ((const char * const *)compatibles);
  panel = gm_device_info_get_display_panel (info);
  if (!panel)
    goto no_panel_info;

  name = gm_display_panel_get_name (panel);
  if (name)
    return g_strdup (name);

 no_panel_info:
  g_warning ("No info for '%s', please update info in gmobile", compatibles[0]);
  return g_strdup (compatibles[0]);
}


static char *
ms_about_panel_get_serial_number (void)
{
  g_autoptr (GError) err = NULL;
  g_auto (GStrv) parts = NULL;
  gboolean success;
  char *contents;

  /* Try serial from /sys/firmware/ first */
  success = g_file_get_contents (SERIAL_NUMBER_DT_FILE, &contents, NULL, &err);
  if (success)
    return contents;

  if (!success)
    g_debug ("Can't get serial number from " SERIAL_NUMBER_DT_FILE ": %s", err->message);
  g_clear_error (&err);

  /* Android kernel command line for non u-boot devices */
  success = g_file_get_contents (KERNEL_CMDLINE_FILE, &contents, NULL, &err);
  if (!success) {
    g_warning ("Can't read " KERNEL_CMDLINE_FILE ": %s", err->message);
    return NULL;
  }

  parts = g_strsplit (contents, " ", -1);
  for (guint i = 0; parts[i]; i++) {
    if (g_str_has_prefix (parts[i], ANDROID_SERIAL_PARAM)) {
      g_autofree char *serial = g_strdup (parts[i] + strlen (ANDROID_SERIAL_PARAM));

      if (!gm_str_is_null_or_empty (serial))
        return g_steal_pointer (&serial);
      else
        break;
    }
  }

  /* No sensible serial found */
  return NULL;
}


static void
on_donate_clicked (MsAboutPanel *self)
{
  g_app_info_launch_default_for_uri ("https://ev.phosh.mobi/donate/", NULL, NULL);
}


static void
on_sensitive_info_clicked (MsAboutPanel *self)
{
  adw_bottom_sheet_set_open (self->sensitive_sheet, TRUE);
}


static GVariant *
subtitle_to_action_target (gpointer unused, const char *subtitle)
{
  return g_variant_new_string (subtitle);
}


static void
ms_about_panel_class_init (MsAboutPanelClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  gtk_widget_class_set_template_from_resource (widget_class,
                                               "/mobi/phosh/MobileSettings/ui/ms-about-panel.ui");

  gtk_widget_class_bind_template_child (widget_class, MsAboutPanel, device_row);
  gtk_widget_class_bind_template_child (widget_class, MsAboutPanel, image_row);
  gtk_widget_class_bind_template_child (widget_class, MsAboutPanel, logo);
  gtk_widget_class_bind_template_child (widget_class, MsAboutPanel, os_row);
  gtk_widget_class_bind_template_child (widget_class, MsAboutPanel, sensitive_info_button);
  gtk_widget_class_bind_template_child (widget_class, MsAboutPanel, sensitive_sheet);
  gtk_widget_class_bind_template_child (widget_class, MsAboutPanel, serial_number_row);
  gtk_widget_class_bind_template_child (widget_class, MsAboutPanel, version_row);

  gtk_widget_class_bind_template_callback (widget_class, on_donate_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_sensitive_info_clicked);
  gtk_widget_class_bind_template_callback (widget_class, subtitle_to_action_target);
}


static void
ms_about_panel_init (MsAboutPanel *self)
{
  g_autofree char *os_info = NULL, *device_info = NULL, *image_info = NULL;

  gtk_widget_init_template (GTK_WIDGET (self));
  gtk_picture_set_resource (self->logo, "/mobi/phosh/MobileSettings/phosh.mobi.svg");

  adw_action_row_set_subtitle (self->version_row, MOBILE_SETTINGS_VERSION);

  os_info = ms_about_panel_get_os_info ();
  if (os_info)
    adw_action_row_set_subtitle (self->os_row, os_info);
  else
    gtk_widget_set_visible (GTK_WIDGET (self->os_row), FALSE);

  image_info = ms_about_panel_get_image_info ();
  if (image_info)
    adw_action_row_set_subtitle (self->image_row, image_info);
  else
    gtk_widget_set_visible (GTK_WIDGET (self->image_row), FALSE);

  device_info = ms_about_panel_get_device_info ();
  if (device_info) {
    g_autofree char *serial_number = NULL;

    adw_action_row_set_subtitle (self->device_row, device_info);

    serial_number = ms_about_panel_get_serial_number ();
    if (serial_number)
      adw_action_row_set_subtitle (self->serial_number_row, serial_number);
    else
      gtk_widget_set_visible (GTK_WIDGET (self->sensitive_info_button), FALSE);
  } else {
    gtk_widget_set_visible (GTK_WIDGET (self->device_row), FALSE);
  }
}
