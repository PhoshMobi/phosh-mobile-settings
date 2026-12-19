/*
 * Copyright (C) 2022 Purism SPC
 *               2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 */


#define G_LOG_DOMAIN "ms-window"

#include "mobile-settings-config.h"

#include "ms-application.h"
#include "ms-cc-panels.h"
#include "ms-window.h"

#include "ms-plugin-panel.h"

#include "conf-tweaks/ms-tweaks-parser.h"
#include "conf-tweaks/ms-tweaks-preferences-page.h"

#include <glib/gi18n.h>


struct _MsWindow {
  AdwApplicationWindow    parent_instance;

  GtkSearchBar           *search_bar;
  GtkSearchEntry         *search_entry;

  AdwNavigationSplitView *split_view;
  AdwViewStack           *stack;
  MsPanelSwitcher        *panel_switcher;
  GListModel *enabled_pages;
  MsPanel                *cc_slot;

  GSettings *settings;
  MsTweaksParser         *ms_tweaks_parser;

  guint idle_filter_id;
  GtkFilterChange         idle_filter_change;
};

G_DEFINE_TYPE (MsWindow, ms_window, ADW_TYPE_APPLICATION_WINDOW)


static void
on_search_entry_changed (GtkSearchEntry *search_entry,
                         MsWindow       *self)
{
  ms_panel_switcher_set_search_query (self->panel_switcher,
                                      gtk_editable_get_text (GTK_EDITABLE (search_entry)));
}


static void
on_search_entry_activated (GtkSearchEntry *search_entry,
                           MsWindow       *self)
{
  ms_panel_switcher_set_active_panel_index (self->panel_switcher, 0);
}


static void
on_search_activated (GtkWidget *widget, const char *action_name, GVariant *param)
{
  MsWindow *self = MS_WINDOW (widget);

  adw_navigation_split_view_set_show_content (self->split_view, FALSE);
  gtk_search_bar_set_search_mode (self->search_bar, TRUE);
}


static void
show_content_cb (MsWindow *self)
{
  const char *panelname;

  adw_navigation_split_view_set_show_content (self->split_view, TRUE);

  panelname = adw_view_stack_get_visible_child_name (self->stack);

  g_settings_set_string (self->settings, "last-panel", panelname);

  /* Clear search entry to display all panels again */
  if (gtk_search_bar_get_search_mode (self->search_bar)) {
    gtk_search_bar_set_search_mode (self->search_bar, FALSE);
    gtk_editable_delete_text (GTK_EDITABLE (self->search_entry), 0, -1);
  }
}


/*
 * Like g-c-c only keep the shown panel around as panels do work (e.g.
 * Wi-Fi scans, audio level monitoring) until they're disposed.
 */
static void
on_visible_child_changed (MsWindow *self)
{
  GtkWidget *child = adw_view_stack_get_visible_child (self->stack);
  GtkWidget *cc_panel;

  if (child == GTK_WIDGET (self->cc_slot))
    return;

  if (self->cc_slot) {
    ms_cc_panels_deactivate (adw_bin_get_child (ADW_BIN (self->cc_slot)));
    adw_bin_set_child (ADW_BIN (self->cc_slot), NULL);
    self->cc_slot = NULL;
  }

  cc_panel = ms_cc_panels_create_panel (adw_view_stack_get_visible_child_name (self->stack));
  if (cc_panel == NULL)
    return;

  self->cc_slot = MS_PANEL (child);
  adw_bin_set_child (ADW_BIN (self->cc_slot), cc_panel);
}


static char *
stack_child_to_title (gpointer target, AdwViewStack *stack, GtkWidget *child)
{
  const char *title;
  AdwViewStackPage *page;

  g_assert (ADW_IS_VIEW_STACK (stack));
  g_assert (GTK_IS_WIDGET (child));

  page = adw_view_stack_get_page (stack, child);
  title = adw_view_stack_page_get_title (page);
  if (title == NULL)
    title = adw_view_stack_page_get_name (page);

  return g_strdup (title);
}


static void
on_idle_filter (gpointer data)
{
  MsWindow *self = data;
  GtkFilter *filter;

  self->idle_filter_id = 0;

  filter = gtk_filter_list_model_get_filter (GTK_FILTER_LIST_MODEL (self->enabled_pages));

  ms_panel_switcher_refilter (self->panel_switcher, self->idle_filter_change);
  gtk_filter_changed (filter, self->idle_filter_change);

  self->idle_filter_change = -1;
}


static void
on_panel_enabled_changed (MsWindow *self, GParamSpec *pspec, MsPanel *panel)
{
  gboolean enabled = ms_panel_get_enabled (panel);
  GtkFilterChange change = enabled ? GTK_FILTER_CHANGE_LESS_STRICT : GTK_FILTER_CHANGE_MORE_STRICT;

  if (!self->idle_filter_id) {
    g_debug ("Scheduling idle filtter");
    self->idle_filter_id = g_idle_add_once (on_idle_filter, self);
    self->idle_filter_change = change;
  } else {
    g_debug ("Reusing idle filtter %u", self->idle_filter_id);
    if (self->idle_filter_change != change)
      self->idle_filter_change = GTK_FILTER_CHANGE_DIFFERENT;
  }
}


static GdkTexture *
create_icon (const char *base64_image, GError **error)
{
  g_autoptr (GBytes) texture_bytes = NULL;
  gsize image_size;

  guchar *image = g_base64_decode (base64_image, &image_size);
  texture_bytes = g_bytes_new_take (image, image_size);
  return gdk_texture_new_from_bytes (texture_bytes, error);
}


static void
add_ms_tweaks_page (gpointer value, gpointer user_data)
{
  MsWindow *self = MS_WINDOW (user_data);
  MsTweaksPage *page_data = (MsTweaksPage *) value;
  MsTweaksPreferencesPage *page_widget = ms_tweaks_preferences_page_new (page_data);
  AdwViewStackPage *stack_page;
  static gboolean section_started;

  if (!page_widget)
    return;

  stack_page = adw_view_stack_add_titled (self->stack,
                                          GTK_WIDGET (page_widget),
                                          page_data->name_i18n,
                                          page_data->name_i18n);

  g_signal_connect_swapped (page_widget,
                            "notify::enabled",
                            G_CALLBACK (on_panel_enabled_changed),
                            self);

  if (page_data->icon) {
    g_autoptr (GError) error = NULL;
    GdkTexture *icon = create_icon (page_data->icon, &error);

    if (icon) {
      g_object_set_data_full (G_OBJECT (stack_page), "ms-tweaks-icon", icon, g_object_unref);
    } else {
      g_warning ("[Page '%s'] Failed to make icon: %s", page_data->name, error->message);
      adw_view_stack_page_set_icon_name (stack_page, "dialog-question-symbolic");
    }
  } else {
    adw_view_stack_page_set_icon_name (stack_page, "conf-tweaks-symbolic");
  }
  if (section_started)
    return;

  section_started = TRUE;
  adw_view_stack_page_set_section_title (stack_page, _("Configurable Tweaks"));
  adw_view_stack_page_set_starts_section (stack_page, TRUE);
}


static void
do_toggle_conf_tweaks (GSettings *settings, char *key, gpointer user_data)
{
  MsWindow *self = MS_WINDOW (user_data);
  gboolean conf_tweaks_enabled = g_settings_get_boolean (settings, key);

  /* Flip! */
  conf_tweaks_enabled = !conf_tweaks_enabled;

  ms_panel_switcher_refilter (self->panel_switcher,
                              conf_tweaks_enabled ? GTK_FILTER_CHANGE_LESS_STRICT : GTK_FILTER_CHANGE_MORE_STRICT);
}


static void
ms_settings_window_constructed (GObject *object)
{
  MsWindow *self = MS_WINDOW (object);
  MsApplication *app = MS_APPLICATION (g_application_get_default ());
  GtkWidget *device_panel;
  GHashTable *parser_page_table = NULL;

  G_OBJECT_CLASS (ms_window_parent_class)->constructed (object);

  if (adw_view_stack_get_child_by_name (self->stack, "device") == NULL) {
    const char *title;

    g_assert (GTK_IS_APPLICATION (app));
    device_panel = ms_application_get_device_panel (app);
    if (device_panel) {
      AdwViewStackPage *page;

      title = ms_plugin_panel_get_title (MS_PLUGIN_PANEL (device_panel));
      page = adw_view_stack_add_titled (self->stack, device_panel, "device", title ?: _("Device"));
      adw_view_stack_page_set_icon_name (page, "phone-symbolic");
    }
  }

  ms_tweaks_parser_parse_definition_files (self->ms_tweaks_parser, TWEAKS_DATA_DIR);
  parser_page_table = ms_tweaks_parser_get_page_table (self->ms_tweaks_parser);

  if (g_hash_table_size (parser_page_table) != 0) {
    g_autoptr (GList) pages_sorted_by_weight = ms_tweaks_parser_sort_by_weight (parser_page_table);
    g_autoptr (GAction) toggle_conf_tweaks = NULL;

    g_list_foreach (pages_sorted_by_weight, add_ms_tweaks_page, self);

    toggle_conf_tweaks = g_settings_create_action (self->settings, "enable-conf-tweaks");
    g_signal_connect (self->settings,
                      "changed::enable-conf-tweaks",
                      G_CALLBACK (do_toggle_conf_tweaks),
                      self);
    g_action_map_add_action (G_ACTION_MAP (app), G_ACTION (toggle_conf_tweaks));
  }
}


static void
ms_settings_window_dispose (GObject *object)
{
  MsWindow *self = MS_WINDOW (object);

  g_clear_handle_id (&self->idle_filter_id, g_source_remove);
  self->cc_slot = NULL;

  g_clear_object (&self->enabled_pages);
  g_clear_object (&self->settings);
  g_clear_object (&self->ms_tweaks_parser);

  G_OBJECT_CLASS (ms_window_parent_class)->dispose (object);
}


static void
ms_window_class_init (MsWindowClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->constructed = ms_settings_window_constructed;
  object_class->dispose = ms_settings_window_dispose;

  gtk_widget_class_set_template_from_resource (widget_class,
                                               "/mobi/phosh/MobileSettings/ui/ms-window.ui");
  gtk_widget_class_bind_template_child (widget_class, MsWindow, search_bar);
  gtk_widget_class_bind_template_child (widget_class, MsWindow, search_entry);
  gtk_widget_class_bind_template_child (widget_class, MsWindow, split_view);
  gtk_widget_class_bind_template_child (widget_class, MsWindow, stack);
  gtk_widget_class_bind_template_child (widget_class, MsWindow, panel_switcher);

  gtk_widget_class_bind_template_callback (widget_class, on_panel_enabled_changed);
  gtk_widget_class_bind_template_callback (widget_class, on_search_entry_changed);
  gtk_widget_class_bind_template_callback (widget_class, on_search_entry_activated);
  gtk_widget_class_bind_template_callback (widget_class, show_content_cb);
  gtk_widget_class_bind_template_callback (widget_class, stack_child_to_title);

  gtk_widget_class_install_action (widget_class, "win.search", NULL, on_search_activated);
}


static gboolean
match_enabled_filter (gpointer item, gpointer user_data)
{
  AdwViewStackPage *view_stack_page = ADW_VIEW_STACK_PAGE (item);
  MsPanel *panel;

  g_return_val_if_fail (ADW_IS_VIEW_STACK_PAGE (item), FALSE);

  panel = MS_PANEL (adw_view_stack_page_get_child (view_stack_page));

  return ms_panel_get_enabled (panel);
}


static void
ms_window_init (MsWindow *self)
{
  GListModel *pages;
  GtkFilter *enabled_filter;

  self->idle_filter_change = -1;
  self->settings = g_settings_new ("mobi.phosh.MobileSettings");
  self->ms_tweaks_parser = ms_tweaks_parser_new ();

  gtk_widget_init_template (GTK_WIDGET (self));

  pages = G_LIST_MODEL (adw_view_stack_get_pages (self->stack));
  enabled_filter = GTK_FILTER (gtk_custom_filter_new (match_enabled_filter, NULL, NULL));
  self->enabled_pages = G_LIST_MODEL (gtk_filter_list_model_new (pages,
                                                                 GTK_FILTER (enabled_filter)));

  show_content_cb (self);
  ms_cc_panels_init_all (self);
  g_signal_connect_object (self->stack,
                           "notify::visible-child",
                           G_CALLBACK (on_visible_child_changed),
                           self,
                           G_CONNECT_SWAPPED);
  on_visible_child_changed (self);

  gtk_search_bar_set_key_capture_widget (self->search_bar, GTK_WIDGET (self));
}


GListModel *
ms_window_get_stack_pages (MsWindow *self)
{
  g_assert (MS_IS_WINDOW (self));

  return self->enabled_pages;
}


MsPanelSwitcher *
ms_window_get_panel_switcher (MsWindow *self)
{
  g_assert (MS_IS_WINDOW (self));

  return self->panel_switcher;
}


void
ms_window_enable_cc_panel (MsWindow *self, const char *name)
{
  GtkWidget *child;

  g_assert (MS_IS_WINDOW (self));

  child = adw_view_stack_get_child_by_name (self->stack, name);
  if (!child) {
    g_critical ("No stack page for panel '%s' found", name);
    return;
  }

  g_assert (MS_IS_PANEL (child));

  ms_panel_set_enabled (MS_PANEL (child), TRUE);
}
