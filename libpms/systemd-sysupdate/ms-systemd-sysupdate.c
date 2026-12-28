/*
 * Copyright (c) 2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Inspired by GNOME Software's gs-plugin-systemd-sysupdate.c
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 */

#define G_LOG_DOMAIN "ms-systemd-sysupdate"

#include "mobile-settings-config.h"

#include "ms-os-feature-priv.h"
#include "ms-os-update-priv.h"
#include "ms-os-updater-priv.h"
#include "ms-dbus-phosh-os-updater.h"
#include "ms-dbus-systemd-sysupdated.h"
#include "ms-systemd-sysupdate.h"

#include <gio/gio.h>

#define OS_UPDATER_BUS_NAME "mobi.phosh.OsUpdater"
#define OS_UPDATER_OBJECT_PATH "/mobi/phosh/OsUpdater"

#define SYSUPDATE_HOST_TARGET_PATH "/org/freedesktop/sysupdate1/target/host"

/**
 * MsSystemdSysupdate:
 *
 * Perform host updates via systemd's sysupdated sysupdate1 DBus
 * interface. Available updates and optional features are taken from
 * phosh-os-updater's `mobi.phosh.OsUpdater` interface.
 *
 * Features are currently enabled via `updatectl`.
 */

/* We can use the session bus for easy mocking, to enable use
 * CFLAGS=-DMS_SYSUPDATE_USE_SESSION meson setup … */
#ifdef MS_SYSUPDATE_USE_SESSION
# define MS_DBUS_BUS (G_BUS_TYPE_SESSION)
#warning "sysupdate1 is using session bus"
#else
# define MS_DBUS_BUS (G_BUS_TYPE_SYSTEM)
#endif


struct _MsSystemdSysupdate {
  MsOsUpdater             parent;

  MsDBusSysupdateManager *manager;
  MsDBusOsUpdater        *os_updater;
  GDBusConnection        *bus;
  GCancellable           *cancel;
  GHashTable             *finished_jobs;
  GPtrArray *targets;
};
G_DEFINE_TYPE (MsSystemdSysupdate, ms_systemd_sysupdate, MS_TYPE_OS_UPDATER)


typedef struct _Target {
  MsDBusSysupdateTarget *target;
  MsSystemdSysupdate    *sysupdate; /* unowned */
  GCancellable          *cancel;

  char      *class;
  char      *name;
  GPtrArray *versions;
} Target;


typedef struct _Version {
  char       *version;
  Target     *target;

  MsDBusSysupdateJob *job_proxy;
  guint64     job_id;
  /* The update's state while the job is running */
  MsOsUpdateState job_state;
  gulong      progress_id;
  gboolean    vacuumed;

  /* The task associated with the current job */
  GTask      *task;
  /* The task for cancelling the current job */
  GTask      *cancel_task;
  MsOsUpdate *os_update;
} Version;


static void version_destroy (Version *version);

static Target *
target_new (const char *name, const char *class, MsSystemdSysupdate *sysupdate)
{
  Target *target = g_new0 (Target, 1);

  target->sysupdate = sysupdate;
  target->cancel = g_cancellable_new ();
  target->name = g_strdup (name);
  target->class = g_strdup (class);
  target->versions = g_ptr_array_new_with_free_func ((GDestroyNotify)version_destroy);

  return target;
}


static void
target_destroy (Target *target)
{
  g_cancellable_cancel (target->cancel);
  g_clear_object (&target->cancel);

  g_clear_object (&target->target);

  g_clear_pointer (&target->name, g_free);
  g_clear_pointer (&target->class, g_free);
  g_clear_pointer (&target->versions, g_ptr_array_unref);

  g_free (target);
}


static Version *
version_new (const char *ver, Target *target)
{
  Version *version = g_new0 (Version, 1);

  version->version = g_strdup (ver);
  version->target = target;

  return version;
}


static void
clear_job_state (Version *version)
{
  g_clear_signal_handler (&version->progress_id, version->job_proxy);
  g_clear_object (&version->job_proxy);
  version->job_id = 0;
}


static void
version_destroy (Version *version)
{
  g_clear_pointer (&version->version, g_free);

  clear_job_state (version);

  g_clear_object (&version->os_update);
  g_clear_object (&version->task);

  g_free (version);
}


static void
on_job_progress (Version *version, GParamSpec *pspec, MsDBusSysupdateJob *job_proxy)
{
  guint progress = ms_dbus_sysupdate_job_get_progress (job_proxy);

  g_assert (MS_IS_OS_UPDATE (version->os_update));

  g_debug ("Job %" G_GUINT64_FORMAT " progress: %u", version->job_id, progress);
  ms_os_update_set_progress (version->os_update, progress);
}


static void
job_finished (Version *version, int status)
{
  MsOsUpdateState state;
  g_autoptr (GTask) task = NULL;
  g_autoptr (GTask) cancel_task = NULL;

  g_return_if_fail (G_IS_TASK (version->task));
  task = g_steal_pointer (&version->task);
  cancel_task = g_steal_pointer (&version->cancel_task);

  /* Clear progress, etc */
  clear_job_state (version);

  state = ms_os_update_get_state (version->os_update);
  if (cancel_task && (status != 0 || state == MS_OS_UPDATE_STATE_FETCHING)) {
    ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_READY);
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Job canceled");
  } else if (status == 0) {
    state = ms_os_update_get_state (version->os_update);
    if (state == MS_OS_UPDATE_STATE_FETCHING)
      state = MS_OS_UPDATE_STATE_FETCHED;
    else if (state == MS_OS_UPDATE_STATE_INSTALLING)
      state = MS_OS_UPDATE_STATE_INSTALLED;

    ms_os_update_set_state (version->os_update, state);
    g_task_return_boolean (task, TRUE);
  } else {
    GError *err;
    GIOErrorEnum code;

    g_debug ("Job in state %d exited with %d", state, status);
    if (status < 0)
      code = g_io_error_from_errno (-status);
    else
      code = G_IO_ERROR_FAILED;

    if (state == MS_OS_UPDATE_STATE_FETCHING)
      err = g_error_new_literal (G_IO_ERROR, code, "Fetch step failed");
    else if (state == MS_OS_UPDATE_STATE_INSTALLING)
      err = g_error_new_literal (G_IO_ERROR, code, "Install step failed");
    else
      err = g_error_new_literal (G_IO_ERROR, code, "Job failed");

    ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_FAILED);
    g_task_return_error (task, err);
  }

  if (cancel_task)
    g_task_return_boolean (cancel_task, TRUE);
}


static void
on_job_proxy_ready (GObject *source_object, GAsyncResult *res, gpointer user_data)
{
  MsSystemdSysupdate *self;
  MsDBusSysupdateJob *job_proxy;
  g_autoptr (GError) err = NULL;
  Version *version = user_data;
  const char *object_path;
  gboolean finished;
  gpointer value;
  guint status;

  job_proxy = ms_dbus_sysupdate_job_proxy_new_finish (res, &err);
  if (!job_proxy) {
    if (!g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      g_autoptr (GTask) task = g_steal_pointer (&version->task);

      g_warning ("Failed to get job proxy for update to %s: %s", version->version, err->message);
      g_task_return_error (task, g_steal_pointer (&err));
    }
    return;
  }

  g_debug ("Got job proxy for update to %s", version->version);
  version->job_proxy = job_proxy;
  version->progress_id = g_signal_connect_swapped (version->job_proxy,
                                                   "notify::progress",
                                                   G_CALLBACK (on_job_progress),
                                                   version);
  /* Only now the job can be canceled */
  ms_os_update_set_state (version->os_update, version->job_state);

  self = version->target->sysupdate;
  object_path = g_dbus_proxy_get_object_path (G_DBUS_PROXY (job_proxy));
  finished = g_hash_table_lookup_extended (self->finished_jobs, object_path, NULL, &value);
  if (finished) {
    g_hash_table_remove (self->finished_jobs, object_path);
    status = GPOINTER_TO_INT (value);
    g_debug ("Job %s finished before proxy was ready, finishing right away", object_path);
    job_finished (version, status);
  }
}


static void on_job_cancel_ready (GObject *source_object, GAsyncResult *res, gpointer user_data);


static void
ms_systemd_sysupdate_cancel_job (MsOsUpdater        *updater,
                                 MsOsUpdate         *update,
                                 MsOsUpdateFlags     flags,
                                 MsOsUpdateState     state,
                                 GCancellable       *cancel,
                                 GAsyncReadyCallback callback,
                                 gpointer            user_data)
{
  MsSystemdSysupdate *self = MS_SYSTEMD_SYSUPDATE (updater);
  Version *version = g_object_get_data (G_OBJECT (update), "sysupdate-version");
  g_autoptr (GTask) task = NULL;

  g_return_if_fail (version);
  g_return_if_fail (version->job_id > 0);
  g_return_if_fail (MS_DBUS_SYSUPDATE_IS_JOB_PROXY (version->job_proxy));
  g_return_if_fail (version->cancel_task == NULL);

  task = g_task_new (self, cancel, callback, user_data);
  g_task_set_source_tag (task, ms_systemd_sysupdate_cancel_job);

  if (ms_os_update_get_state (update) != state) {
    GError *err;

    err = g_error_new_literal (G_IO_ERROR,
                               G_IO_ERROR_INVALID_ARGUMENT,
                               "Update not in cancellable state");
    g_task_return_error (task, g_steal_pointer (&err));
    return;
  }

  version->cancel_task = g_steal_pointer (&task);

  ms_dbus_sysupdate_job_call_cancel (version->job_proxy,
                                     G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION,
                                     -1,
                                     version->target->cancel,
                                     on_job_cancel_ready,
                                     version);
}


static void
on_job_cancel_ready (GObject *source_object, GAsyncResult *res, gpointer user_data)
{
  g_autoptr (GError) err = NULL;
  gboolean success;
  Version *version = user_data;
  g_autoptr (GTask) task = NULL;

  success = ms_dbus_sysupdate_job_call_cancel_finish (MS_DBUS_SYSUPDATE_JOB (source_object),
                                                      res,
                                                      &err);
  if (!success) {
    if (!g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      task = g_steal_pointer (&version->cancel_task);
      /* Job finished meanwhile */
      if (task == NULL)
        return;

      if (g_dbus_error_is_remote_error (err) &&
          g_strcmp0 (g_dbus_error_get_remote_error (err),
                     "org.freedesktop.DBus.Error.UnknownObj") == 0) {
        g_message ("Job for %s is already gone, nothing to cancel", version->version);
        ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_FAILED);
        g_task_return_boolean (task, TRUE);
        return;
      }

      g_warning ("Failed to cancel job for %s: %s", version->version, err->message);
      /* Job status will be set in `job-removed` */
      g_task_return_error (task, g_steal_pointer (&err));
    }
    return;
  }

  /* The job is still shutting down, we're done when handling `job-removed` */
}


static void
ms_systemd_sysupdate_cancel_install_update (MsOsUpdater        *updater,
                                            MsOsUpdate         *update,
                                            MsOsUpdateFlags     flags,
                                            GCancellable       *cancel,
                                            GAsyncReadyCallback callback,
                                            gpointer            user_data)
{
  ms_systemd_sysupdate_cancel_job (updater,
                                   update,
                                   flags,
                                   MS_OS_UPDATE_STATE_INSTALLING,
                                   cancel,
                                   callback,
                                   user_data);
}


static void on_target_install_update_ready (GObject *source_object, GAsyncResult *res,
                                            gpointer user_data);


static void
ms_systemd_sysupdate_install_update (MsOsUpdater        *updater,
                                     MsOsUpdate         *update,
                                     MsOsUpdateFlags     flags,
                                     GCancellable       *cancel,
                                     GAsyncReadyCallback callback,
                                     gpointer            user_data)
{
  MsSystemdSysupdate *self = MS_SYSTEMD_SYSUPDATE (updater);
  Version *version = g_object_get_data (G_OBJECT (update), "sysupdate-version");
  /* We only know about the newest version. sysupdate1 allows the user
   * to install that without creds */
  const char *new_version = "";
  GTask *task;

  g_return_if_fail (version);
  g_return_if_fail (version->job_id == 0);

  task = g_task_new (self, cancel, callback, user_data);
  g_task_set_source_tag (task, ms_systemd_sysupdate_install_update);
  version->task = g_steal_pointer (&task);

  /* Job ids start over when sysupdated restarts so don't match against old jobs */
  g_hash_table_remove_all (self->finished_jobs);
  ms_dbus_sysupdate_target_call_install (version->target->target,
                                         new_version,
                                         0,
                                         G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION,
                                         -1,
                                         version->target->cancel,
                                         on_target_install_update_ready,
                                         version);
}


static void
on_target_install_update_ready (GObject *source_object, GAsyncResult *res, gpointer user_data)
{
  g_autofree char *new_version = NULL;
  g_autofree char *job_path = NULL;
  g_autoptr (GError) err = NULL;
  guint64 job_id;
  gboolean success;
  Version *version = user_data;

  success = ms_dbus_sysupdate_target_call_install_finish (MS_DBUS_SYSUPDATE_TARGET (source_object),
                                                          &new_version,
                                                          &job_id,
                                                          &job_path,
                                                          res,
                                                          &err);
  if (!success) {
    if (g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      g_debug ("Canceled install");
    } else {
      g_autoptr (GTask) task = g_steal_pointer (&version->task);

      g_debug ("Can't start install job: %d", err->code);
      if (g_dbus_error_is_remote_error (err) &&
          g_strcmp0 (g_dbus_error_get_remote_error (err),
                     "org.freedesktop.sysupdate1.NoCandidate") == 0) {
        /* When writing to a partition install is a noop */
        g_debug ("Version %s already installed", version->version);
        ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_INSTALLED);
        g_task_return_boolean (task, TRUE);
        return;
      }

      g_warning ("Failed to trigger install job for %s: %s", version->version, err->message);
      ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_FAILED);
      g_task_return_error (task, g_steal_pointer (&err));
    }
    return;
  }

  g_assert (g_task_get_source_tag (version->task) == ms_systemd_sysupdate_install_update);
  version->job_state = MS_OS_UPDATE_STATE_INSTALLING;
  g_debug ("Getting proxy for %" G_GUINT64_FORMAT " %s", job_id, job_path);
  version->job_id = job_id;

  ms_dbus_sysupdate_job_proxy_new (g_dbus_proxy_get_connection (G_DBUS_PROXY (source_object)),
                                   G_DBUS_PROXY_FLAGS_NONE,
                                   "org.freedesktop.sysupdate1",
                                   job_path,
                                   version->target->cancel,
                                   on_job_proxy_ready,
                                   version);
}


static void
ms_systemd_sysupdate_cancel_fetch_update (MsOsUpdater        *updater,
                                          MsOsUpdate         *update,
                                          MsOsUpdateFlags     flags,
                                          GCancellable       *cancel,
                                          GAsyncReadyCallback callback,
                                          gpointer            user_data)
{
  ms_systemd_sysupdate_cancel_job (updater,
                                   update,
                                   flags,
                                   MS_OS_UPDATE_STATE_FETCHING,
                                   cancel,
                                   callback,
                                   user_data);
}


static void
on_updatectl_ready (GObject *source_object, GAsyncResult *res, gpointer user_data)
{
  GSubprocess *updatectl = G_SUBPROCESS (source_object);
  g_autoptr (GTask) task = G_TASK (user_data);
  g_autofree char *stderr_buf = NULL;
  g_autoptr (GError) err = NULL;

  if (!g_subprocess_communicate_utf8_finish (updatectl, res, NULL, &stderr_buf, &err)) {
    g_task_return_error (task, g_steal_pointer (&err));
    return;
  }

  if (!g_subprocess_get_successful (updatectl)) {
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s",
                             stderr_buf ? g_strstrip (stderr_buf) : "updatectl failed");
    return;
  }

  g_task_return_boolean (task, TRUE);
}


static void
run_updatectl (GTask *task, const char * const *argv)
{
  g_autoptr (GSubprocess) updatectl = NULL;
  g_autoptr (GError) err = NULL;

  /* This triggers an ugly polkit prompt atm */
  updatectl = g_subprocess_newv (argv,
                                 G_SUBPROCESS_FLAGS_STDIN_PIPE |
                                 G_SUBPROCESS_FLAGS_STDOUT_SILENCE |
                                 G_SUBPROCESS_FLAGS_STDERR_PIPE,
                                 &err);
  if (updatectl == NULL) {
    g_task_return_error (task, g_steal_pointer (&err));
    return;
  }

  g_subprocess_communicate_utf8_async (updatectl,
                                       NULL,
                                       g_task_get_cancellable (task),
                                       on_updatectl_ready,
                                       g_object_ref (task));
}


static void acquire_update (Version *version);


static void
on_vacuum_ready (GObject *source_object, GAsyncResult *res, gpointer user_data)
{
  g_autoptr (GError) err = NULL;
  g_autoptr (GTask) task = NULL;
  Version *version = user_data;

  if (g_task_propagate_boolean (G_TASK (res), &err)) {
    acquire_update (version);
    return;
  }

  if (g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;

  g_warning ("Failed to clean up partial update: %s", err->message);
  ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_FAILED);
  task = g_steal_pointer (&version->task);
  g_task_return_error (task, g_steal_pointer (&err));
}


static void
vacuum (Version *version)
{
  const char *argv[] = { "updatectl", "vacuum", "host", NULL };
  g_autoptr (GTask) task = NULL;

  version->vacuumed = TRUE;
  task = g_task_new (version->target->sysupdate, version->target->cancel, on_vacuum_ready, version);
  g_task_set_source_tag (task, vacuum);
  run_updatectl (task, argv);
}


static void
on_target_acquire_update_ready (GObject *source_object, GAsyncResult *res, gpointer user_data)
{
  g_autofree char *new_version = NULL;
  g_autofree char *job_path = NULL;
  g_autoptr (GError) err = NULL;
  guint64 job_id;
  gboolean success;
  Version *version = user_data;

  success = ms_dbus_sysupdate_target_call_acquire_finish (MS_DBUS_SYSUPDATE_TARGET (source_object),
                                                          &new_version,
                                                          &job_id,
                                                          &job_path,
                                                          res,
                                                          &err);
  if (!success) {
    if (g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      g_debug ("Canceled acquire");
    } else if (!version->vacuumed &&
               g_dbus_error_is_remote_error (err) &&
               g_strcmp0 (g_dbus_error_get_remote_error (err), "System.Error.EUCLEAN") == 0) {
      /* sysupdate can't resume partial downloads, e.g. from a canceled update */
      g_debug ("Version %s partially fetched, cleaning up", version->version);
      vacuum (version);
    } else {
      g_autoptr (GTask) task = g_steal_pointer (&version->task);

      g_debug ("Can't start acquire job: %d", err->code);
      if (g_dbus_error_is_remote_error (err) &&
          g_strcmp0 (g_dbus_error_get_remote_error (err),
                     "org.freedesktop.sysupdate1.NoCandidate") == 0) {
        g_debug ("Version %s already fetched", version->version);
        ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_FETCHED);
        g_task_return_boolean (task, TRUE);
        return;
      }

      g_warning ("Failed to trigger install job for %s: %s", version->version, err->message);
      ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_FAILED);
      g_task_return_error (task, g_steal_pointer (&err));
    }
    return;
  }

  version->job_state = MS_OS_UPDATE_STATE_FETCHING;
  g_debug ("Getting proxy for %" G_GUINT64_FORMAT " %s", job_id, job_path);
  version->job_id = job_id;
  ms_dbus_sysupdate_job_proxy_new (g_dbus_proxy_get_connection (G_DBUS_PROXY (source_object)),
                                   G_DBUS_PROXY_FLAGS_NONE,
                                   "org.freedesktop.sysupdate1",
                                   job_path,
                                   version->target->cancel,
                                   on_job_proxy_ready,
                                   version);
}


static void
acquire_update (Version *version)
{
  MsSystemdSysupdate *self = version->target->sysupdate;
  /* We only know about the newest version. sysupdate1 allows the user
   * to install that without creds */
  const char *new_version = "";

  /* Job ids start over when sysupdated restarts so don't match against old jobs */
  g_hash_table_remove_all (self->finished_jobs);
  ms_dbus_sysupdate_target_call_acquire (version->target->target,
                                         new_version,
                                         0,
                                         G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION,
                                         -1,
                                         version->target->cancel,
                                         on_target_acquire_update_ready,
                                         version);
}


static void
ms_systemd_sysupdate_fetch_update (MsOsUpdater        *updater,
                                   MsOsUpdate         *update,
                                   MsOsUpdateFlags     flags,
                                   GCancellable       *cancel,
                                   GAsyncReadyCallback callback,
                                   gpointer            user_data)
{
  MsSystemdSysupdate *self = MS_SYSTEMD_SYSUPDATE (updater);
  Version *version = g_object_get_data (G_OBJECT (update), "sysupdate-version");
  GTask *task;

  g_return_if_fail (version);
  g_return_if_fail (version->job_id == 0);

  task = g_task_new (self, cancel, callback, user_data);
  g_task_set_source_tag (task, ms_systemd_sysupdate_install_update);
  version->task = g_steal_pointer (&task);

  version->vacuumed = FALSE;
  acquire_update (version);
}


static int
compare_feature (gconstpointer a, gconstpointer b, gpointer user_data)
{
  return g_strcmp0 (ms_os_feature_get_name (MS_OS_FEATURE ((gpointer)a)),
                    ms_os_feature_get_name (MS_OS_FEATURE ((gpointer)b)));
}


static void
on_list_features_ready (GObject *source_object, GAsyncResult *res, gpointer user_data)
{
  g_autoptr (GTask) task = G_TASK (user_data);
  g_autoptr (GListStore) features = g_list_store_new (MS_TYPE_OS_FEATURE);
  g_autoptr (GVariant) ret = NULL;
  g_autoptr (GError) err = NULL;
  GVariantIter iter;
  const char *name;
  GVariant *dict;

  if (!ms_dbus_os_updater_call_list_features_finish (MS_DBUS_OS_UPDATER (source_object),
                                                     &ret,
                                                     res,
                                                     &err)) {
    /* UnknownMethod: phosh-os-updater predates ListFeatures */
    if (g_error_matches (err, G_DBUS_ERROR, G_DBUS_ERROR_NOT_SUPPORTED) ||
        g_error_matches (err, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD)) {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                               "Optional features not supported");
      return;
    }

    g_dbus_error_strip_remote_error (err);
    g_task_return_error (task, g_steal_pointer (&err));
    return;
  }

  g_variant_iter_init (&iter, ret);
  while (g_variant_iter_next (&iter, "{&s@a{sv}}", &name, &dict)) {
    g_autoptr (MsOsFeature) feature = NULL;
    g_autofree const char **documentation = NULL;
    const char *description = NULL;
    gboolean enabled = FALSE;

    g_variant_lookup (dict, "Description", "&s", &description);
    g_variant_lookup (dict, "Documentation", "^a&s", &documentation);
    g_variant_lookup (dict, "Enabled", "b", &enabled);

    feature = ms_os_feature_new (name, description, documentation, enabled);
    g_list_store_append (features, feature);
    g_variant_unref (dict);
  }
  g_list_store_sort (features, compare_feature, NULL);

  g_task_return_pointer (task, g_steal_pointer (&features), g_object_unref);
}


static void
ms_systemd_sysupdate_list_features (MsOsUpdater        *updater,
                                    GCancellable       *cancel,
                                    GAsyncReadyCallback callback,
                                    gpointer            user_data)
{
  MsSystemdSysupdate *self = MS_SYSTEMD_SYSUPDATE (updater);
  g_autoptr (GTask) task = NULL;

  task = g_task_new (self, cancel, callback, user_data);
  g_task_set_source_tag (task, ms_systemd_sysupdate_list_features);

  if (!ms_os_updater_get_supported (updater)) {
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                             "Optional features not supported");
    return;
  }

  ms_dbus_os_updater_call_list_features (self->os_updater,
                                         G_DBUS_CALL_FLAGS_NONE,
                                         -1,
                                         cancel,
                                         on_list_features_ready,
                                         g_steal_pointer (&task));
}


static void
ms_systemd_sysupdate_set_feature_enabled (MsOsUpdater        *updater,
                                          const char         *name,
                                          gboolean            enabled,
                                          GCancellable       *cancel,
                                          GAsyncReadyCallback callback,
                                          gpointer            user_data)
{
  MsSystemdSysupdate *self = MS_SYSTEMD_SYSUPDATE (updater);
  const char *argv[] = { "updatectl", enabled ? "enable" : "disable", name, NULL };
  g_autoptr (GTask) task = NULL;

  task = g_task_new (self, cancel, callback, user_data);
  g_task_set_source_tag (task, ms_systemd_sysupdate_set_feature_enabled);

  /* TODO: Use sysupdate's varlink API once available. */
  run_updatectl (task, argv);
}


static Version *
get_version (MsSystemdSysupdate *self, const char *ver)
{
  Target *target = g_ptr_array_index (self->targets, 0);
  Version *version;

  for (guint i = 0; i < target->versions->len; i++) {
    version = g_ptr_array_index (target->versions, i);

    if (g_strcmp0 (version->version, ver) == 0)
      return version;
  }

  version = version_new (ver, target);
  version->os_update = ms_os_update_new (version->version);
  /* TODO: we should use a derived class but this updater will be replaced with systemd 262 */
  g_object_set_data (G_OBJECT (version->os_update), "sysupdate-version", version);
  ms_os_update_set_state (version->os_update, MS_OS_UPDATE_STATE_READY);
  g_ptr_array_add (target->versions, version);

  return version;
}


static void
on_os_updater_update_changed (MsSystemdSysupdate *self)
{
  const char *ver = NULL;
  Version *version;

  if (ms_dbus_os_updater_get_update_available (self->os_updater))
    ver = ms_dbus_os_updater_get_update_version (self->os_updater);

  if (ver == NULL || ver[0] == '\0') {
    ms_os_updater_set_latest_update (MS_OS_UPDATER (self), NULL);
    return;
  }

  g_debug ("Update %s is available", ver);
  version = get_version (self, ver);
  ms_os_updater_set_latest_update (MS_OS_UPDATER (self), version->os_update);
}


static void
on_os_updater_name_owner_changed (MsSystemdSysupdate *self)
{
  g_autofree char *owner = g_dbus_proxy_get_name_owner (G_DBUS_PROXY (self->os_updater));

  g_debug ("%s %s", OS_UPDATER_BUS_NAME, owner ? "present" : "absent");
  ms_os_updater_set_supported (MS_OS_UPDATER (self), !!owner);
  ms_os_updater_set_ready (MS_OS_UPDATER (self), !!owner);
}


static void
on_job_removed (MsSystemdSysupdate *self, guint64 job_id, const char *job_path, int status)
{
  g_debug ("Job %" G_GUINT64_FORMAT " at %s finished: %d", job_id, job_path, status);

  g_return_if_fail (MS_IS_SYSTEMD_SYSUPDATE (self));

  for (guint i = 0; i < self->targets->len; i++) {
    Target *target = g_ptr_array_index (self->targets, i);

    for (guint j = 0; j < target->versions->len; j++) {
      Version *version = g_ptr_array_index (target->versions, j);

      if (version->job_proxy == NULL)
        continue;

      if (version->job_id != job_id)
        continue;

      if (g_strcmp0 (g_dbus_proxy_get_object_path (G_DBUS_PROXY (version->job_proxy)), job_path))
        continue;

      g_debug ("Found removed job %" G_GUINT64_FORMAT, job_id);

      job_finished (version, status);
      return;
    }
  }
  g_debug ("No matching job for %" G_GUINT64_FORMAT " at %s found.", job_id, job_path);
  /* Keep job path around to check against it when the proxy becomes ready */
  g_hash_table_insert (self->finished_jobs, g_strdup (job_path), GINT_TO_POINTER (status));
}


static void
check_service (MsSystemdSysupdate *self)
{
  g_autoptr (GError) err = NULL;
  g_autoptr (GDBusConnection) session_bus = NULL;
  Target *target;

  /* Only talk to sysupdated once we need to fetch or install an update */
  self->manager =
    ms_dbus_sysupdate_manager_proxy_new_sync (self->bus,
                                              G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES |
                                              G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START_AT_CONSTRUCTION,
                                              "org.freedesktop.sysupdate1",
                                              "/org/freedesktop/sysupdate1",
                                              NULL,
                                              &err);
  if (self->manager == NULL) {
    g_debug ("Failed to get sysupdate_proxy: %s", err->message);
    return;
  }

  g_signal_connect_object (self->manager,
                           "job-removed",
                           G_CALLBACK (on_job_removed),
                           self,
                           G_CONNECT_SWAPPED);

  target = target_new ("host", "host", self);
  g_ptr_array_add (self->targets, target);
  target->target =
    ms_dbus_sysupdate_target_proxy_new_sync (self->bus,
                                             G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES |
                                             G_DBUS_PROXY_FLAGS_DO_NOT_CONNECT_SIGNALS |
                                             G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START_AT_CONSTRUCTION,
                                             "org.freedesktop.sysupdate1",
                                             SYSUPDATE_HOST_TARGET_PATH,
                                             NULL,
                                             &err);
  if (target->target == NULL) {
    g_debug ("Failed to get sysupdate target proxy: %s", err->message);
    return;
  }

  session_bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, &err);
  if (session_bus == NULL) {
    g_debug ("Failed to get session bus: %s", err->message);
    return;
  }

  /* phosh-os-updater is assumed always running as it needs to notify about updates */
  self->os_updater = ms_dbus_os_updater_proxy_new_sync (session_bus,
                                                        G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
                                                        OS_UPDATER_BUS_NAME,
                                                        OS_UPDATER_OBJECT_PATH,
                                                        NULL,
                                                        &err);
  if (self->os_updater == NULL) {
    g_debug ("Failed to get os-updater proxy: %s", err->message);
    return;
  }

  g_signal_connect_object (self->os_updater,
                           "notify::g-name-owner",
                           G_CALLBACK (on_os_updater_name_owner_changed),
                           self,
                           G_CONNECT_SWAPPED);
  g_signal_connect_object (self->os_updater,
                           "notify::update-available",
                           G_CALLBACK (on_os_updater_update_changed),
                           self,
                           G_CONNECT_SWAPPED);
  g_signal_connect_object (self->os_updater,
                           "notify::update-version",
                           G_CALLBACK (on_os_updater_update_changed),
                           self,
                           G_CONNECT_SWAPPED);

  on_os_updater_name_owner_changed (self);
  on_os_updater_update_changed (self);
}


static void
ms_systemd_sysupdate_dispose (GObject *object)
{
  MsSystemdSysupdate *self = MS_SYSTEMD_SYSUPDATE (object);

  ms_os_updater_set_latest_update (MS_OS_UPDATER (self), NULL);

  g_cancellable_cancel (self->cancel);
  g_clear_object (&self->cancel);

  g_clear_object (&self->os_updater);
  g_clear_object (&self->manager);
  g_clear_object (&self->bus);
  g_clear_pointer (&self->targets, g_ptr_array_unref);
  g_clear_pointer (&self->finished_jobs, g_hash_table_unref);

  G_OBJECT_CLASS (ms_systemd_sysupdate_parent_class)->dispose (object);
}


static void
ms_systemd_sysupdate_class_init (MsSystemdSysupdateClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  MsOsUpdaterClass *os_updater_class = MS_OS_UPDATER_CLASS (klass);

  object_class->dispose = ms_systemd_sysupdate_dispose;

  os_updater_class->fetch_update = ms_systemd_sysupdate_fetch_update;
  os_updater_class->cancel_fetch_update = ms_systemd_sysupdate_cancel_fetch_update;
  os_updater_class->install_update = ms_systemd_sysupdate_install_update;
  os_updater_class->cancel_install_update = ms_systemd_sysupdate_cancel_install_update;
  os_updater_class->list_features = ms_systemd_sysupdate_list_features;
  os_updater_class->set_feature_enabled = ms_systemd_sysupdate_set_feature_enabled;
}


static void
ms_systemd_sysupdate_init (MsSystemdSysupdate *self)
{
  g_autoptr (GError) err = NULL;
  self->cancel = g_cancellable_new ();
  self->bus = g_bus_get_sync (MS_DBUS_BUS, NULL, &err);
  self->targets = g_ptr_array_new_with_free_func ((GDestroyNotify)target_destroy);
  self->finished_jobs = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  if (self->bus)
    check_service (self);
  else
    g_debug ("sysupdate: Can't connect to dbus");
}


MsSystemdSysupdate *
ms_systemd_sysupdate_new (void)
{
  return g_object_new (MS_TYPE_SYSTEMD_SYSUPDATE, NULL);
}
