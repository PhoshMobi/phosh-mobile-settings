# Copyright (C) 2026 Phosh.mobi e.V.
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Mock org.freedesktop.sysupdate1 on the session bus
#
# python3 -m dbusmock --template tests/mocks/sysupdate.py

import ctypes
import dbus
import dbusmock
import time

from types import MethodType

import gi

from gi.repository import GLib

BUS_NAME = "org.freedesktop.sysupdate1"
MAIN_OBJ = "/org/freedesktop/sysupdate1"
MAIN_IFACE = "org.freedesktop.sysupdate1.Manager"
TARGET_IFACE =  "org.freedesktop.sysupdate1.Target"
JOB_IFACE = "org.freedesktop.sysupdate1.Job"

SYSTEM_BUS = False

TARGET_PATH = "/org/freedesktop/sysupdate1/target/host"

DEFAULT_JOB_PROGRESS = 10
DEFAULT_JOB_TIMEOUT = 500

def remove_job(self, job_path, exitcode=0):
    # Emit JobRemoved
    job = dbusmock.get_object(job_path)
    if job.timeout_id:
        print(f"Removing progress source id: {job.timeout_id}")
        GLib.source_remove(job.timeout_id)
        job.timeout_id = 0

    num = int(job_path.rsplit('/', maxsplit=1)[-1])
    self.EmitSignal(MAIN_IFACE,
                    "JobRemoved",
                    "toi",
                    [
                        num,
                        dbus.ObjectPath(job_path),
                        exitcode,
                    ])
    self.RemoveObject(job_path)


def update_job(target):
    job = dbusmock.get_object(target.job_path)
    job.progress += DEFAULT_JOB_PROGRESS
    job.Set(JOB_IFACE, "Progress",  dbus.UInt32(min(100, job.progress)))

    if job.progress >= 100:
        main_obj = dbusmock.get_object(MAIN_OBJ)
        remove_job(main_obj, target.job_path)
        return False

    return True


def CancelJob(job):
    main_obj = dbusmock.get_object(MAIN_OBJ)
    remove_job(main_obj, job.path, 15)


def AcquireOrInstall(target, ver):
    target.job_num += 1
    target.job_path = f"/org/freedesktop/sysupdate1/job/{target.job_num}"
    ret = (ver, target.job_num, target.job_path)

    target.AddObject(
        target.job_path,
        JOB_IFACE,
        {"Progress":  dbus.UInt32(0)},
        [
            ("Cancel", "", "", "self.CancelJob()"),
        ],
    )
    job = dbusmock.get_object(target.job_path)
    job.CancelJob = MethodType(CancelJob, job)

    job.progress = 0
    job.timeout_id = GLib.timeout_add(DEFAULT_JOB_TIMEOUT, target.update_job)

    return ret


def load(mock, _params):

    mock.AddObject(
        TARGET_PATH,
        TARGET_IFACE,
        {},
        [
            ("Acquire", "st", "sto", "ret = self.Acquire(args[0])"),
            ("Install", "st", "sto", "ret = self.Install(args[0])"),
        ],
    )

    target = dbusmock.get_object(TARGET_PATH)
    target.job_num = 0
    target.job_path = None

    target.Install = MethodType(AcquireOrInstall, target)
    target.Acquire = MethodType(AcquireOrInstall, target)
    target.update_job = MethodType(update_job, target)

    print(f"{BUS_NAME} mock running")
