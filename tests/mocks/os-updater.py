# Copyright (C) 2026 Phosh.mobi e.V.
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Mock phosh-os-updater's mobi.phosh.OsUpdater on the session bus
#
# python3 -m dbusmock --template tests/mocks/os-updater.py
#
# Change the update with e.g.:
#
# gdbus call --session -d mobi.phosh.OsUpdater -o /mobi/phosh/OsUpdater \
#   -m org.freedesktop.DBus.Mock.UpdateProperties mobi.phosh.OsUpdater \
#   "{'UpdateAvailable': <false>, 'UpdateVersion': <''>}"
#
# Toggle a feature (like `updatectl enable devel` would) with:
#
# gdbus call --session -d mobi.phosh.OsUpdater -o /mobi/phosh/OsUpdater \
#   -m mobi.phosh.OsUpdater.Mock.SetFeatureEnabled devel true
#
# Make ListFeatures fail with e.g.:
#
# gdbus call --session -d mobi.phosh.OsUpdater -o /mobi/phosh/OsUpdater \
#   -m mobi.phosh.OsUpdater.Mock.SetError org.freedesktop.DBus.Error.NotSupported

import dbus

from types import MethodType

BUS_NAME = "mobi.phosh.OsUpdater"
MAIN_OBJ = "/mobi/phosh/OsUpdater"
MAIN_IFACE = "mobi.phosh.OsUpdater"
MOCK_IFACE = "mobi.phosh.OsUpdater.Mock"

SYSTEM_BUS = False


def feature(description, documentation, enabled):
    return {
        "Description": dbus.String(description, variant_level=1),
        "Documentation": dbus.Array(documentation, signature="s", variant_level=1),
        "Enabled": dbus.Boolean(enabled, variant_level=1),
    }


def ListFeatures(self):
    if self.error:
        raise dbus.exceptions.DBusException("Mock error", name=self.error)
    return dbus.Dictionary(self.features, signature="sa{sv}")


def SetFeatureEnabled(self, name, enabled):
    self.features[name]["Enabled"] = dbus.Boolean(enabled, variant_level=1)


def SetFeatures(self, features):
    self.features = features


def SetError(self, error):
    self.error = error


def load(mock, _params):
    mock.AddProperties(
        MAIN_IFACE,
        {
            "UpdateAvailable": dbus.Boolean(True),
            "UpdateVersion": dbus.String("0.0.20260604.1"),
        },
    )

    mock.features = {
        "devel": feature("Development tools", ["https://phosh.mobi/", "man:sysupdate.features(5)"], False),
        "a-feature": feature("", [], True),
        "markup": feature("Uses <b>markup</b> & entities", ["man:foo(1)"], True),
    }
    mock.error = ""
    mock.ListFeatures = MethodType(ListFeatures, mock)
    mock.SetFeatureEnabled = MethodType(SetFeatureEnabled, mock)
    mock.SetFeatures = MethodType(SetFeatures, mock)
    mock.SetError = MethodType(SetError, mock)

    mock.AddMethods(
        MAIN_IFACE,
        [
            ("ListFeatures", "", "a{sa{sv}}", "ret = self.ListFeatures()"),
        ],
    )
    mock.AddMethods(
        MOCK_IFACE,
        [
            ("SetFeatureEnabled", "sb", "", "self.SetFeatureEnabled(args[0], args[1])"),
            ("SetFeatures", "a{sa{sv}}", "", "self.SetFeatures(args[0])"),
            ("SetError", "s", "", "self.SetError(args[0])"),
        ],
    )

    print(f"{BUS_NAME} mock running")
