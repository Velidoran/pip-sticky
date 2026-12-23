#!/usr/bin/env python3
"""A lab stand-in for a second Blip, over the PC's own Bluetooth.

For the mutual exchange (Stage 1 part 2, docs/ARCHITECTURE_PLAN.md §4.2)
while there is only one Sticky. It speaks Blip's BLE profile through BlueZ
(bluetoothd) over D-Bus:

  lab_ble_pip.py peripheral   advertise as a Blip that is Visible and open to
                              meet, with Blip's GATT service, and print each
                              Blip that says hello (writes to the hello
                              characteristic). Runs until Ctrl-C.
  lab_ble_pip.py greet        find a Blip that is Visible and open to meet,
                              connect, say hello by writing this one's
                              profile to it, and disconnect.

Needs python3-dbus and python3-gi; no sudo. The lab Blip's id is random each
run. Blips are shown as Blip-XXXX, as on Blip's own screen; no addresses are
printed.
"""
import argparse
import random
import struct
import sys
import time

import dbus
import dbus.exceptions
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

BLUEZ = "org.bluez"
OBJECT_MANAGER = "org.freedesktop.DBus.ObjectManager"
PROPERTIES = "org.freedesktop.DBus.Properties"
GATT_SERVICE = "org.bluez.GattService1"
GATT_CHARACTERISTIC = "org.bluez.GattCharacteristic1"
ADVERTISEMENT = "org.bluez.LEAdvertisement1"

# Blip's 128-bit UUIDs (pip/social/stage1.h stores them little-endian; these
# are the usual big-endian strings). The advertisement carries Blip's service
# data under SERVICE_UUID (no company ID since 2026-12-15).
SERVICE_UUID = "7f1c1a00-5b2e-4b8e-9c55-50495046355a"
PROFILE_UUID = "7f1c1a01-5b2e-4b8e-9c55-50495046355a"
HELLO_UUID = "7f1c1a02-5b2e-4b8e-9c55-50495046355a"
VERSION = 2  # kStage1Version
FLAG_DISCOVERABLE = 0x01
FLAG_OPEN_TO_MEET = 0x02


def profile_bytes(pip_id, seed, mood, flags):
    """The 15-byte profile: 'P','i', version, id (LE), seed (LE), mood, flags."""
    return b"Pi" + bytes([VERSION]) + struct.pack("<QHBB", pip_id, seed, mood, flags)


def service_data(pip_id, flags):
    """The advertisement's 10-byte payload: version, id (LE), flags."""
    return bytes([VERSION]) + struct.pack("<QB", pip_id, flags)


def parse_service_data(data):
    data = bytes(data)
    if len(data) < 10 or data[0] < 2:
        return None
    pip_id, flags = struct.unpack("<QB", data[1:10])
    return pip_id, flags


def parse_profile(data):
    data = bytes(data)
    if len(data) < 15 or data[:2] != b"Pi":
        return None
    pip_id, _seed, _mood, flags = struct.unpack("<QHBB", data[3:15])
    return pip_id, flags


def label(pip_id):
    return "Blip-%04X" % ((pip_id >> 48) & 0xFFFF)


def find_adapter(bus):
    objects = dbus.Interface(bus.get_object(BLUEZ, "/"), OBJECT_MANAGER).GetManagedObjects()
    for path, interfaces in objects.items():
        if "org.bluez.GattManager1" in interfaces and "org.bluez.LEAdvertisingManager1" in interfaces:
            return path
    sys.exit("no Bluetooth adapter with BLE peripheral support")


class Application(dbus.service.Object):
    def __init__(self, bus):
        self.path = "/org/pip/lab"
        self.services = []
        super().__init__(bus, self.path)

    @dbus.service.method(OBJECT_MANAGER, out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        objects = {}
        for service in self.services:
            objects[dbus.ObjectPath(service.path)] = service.properties()
            for characteristic in service.characteristics:
                objects[dbus.ObjectPath(characteristic.path)] = characteristic.properties()
        return objects


class Service(dbus.service.Object):
    def __init__(self, bus, path, uuid):
        self.path = path
        self.uuid = uuid
        self.characteristics = []
        super().__init__(bus, path)

    def properties(self):
        return {GATT_SERVICE: {
            "UUID": self.uuid,
            "Primary": True,
            "Characteristics": dbus.Array([dbus.ObjectPath(c.path) for c in self.characteristics], signature="o"),
        }}

    @dbus.service.method(PROPERTIES, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        return self.properties()[GATT_SERVICE]


class Characteristic(dbus.service.Object):
    def __init__(self, bus, service, index, uuid, flags, value=b"", on_write=None):
        self.path = f"{service.path}/char{index}"
        self.service = service
        self.uuid = uuid
        self.flags = flags
        self.value = value
        self.on_write = on_write
        super().__init__(bus, self.path)

    def properties(self):
        return {GATT_CHARACTERISTIC: {
            "Service": dbus.ObjectPath(self.service.path),
            "UUID": self.uuid,
            "Flags": dbus.Array(self.flags, signature="s"),
        }}

    @dbus.service.method(PROPERTIES, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        return self.properties()[GATT_CHARACTERISTIC]

    @dbus.service.method(GATT_CHARACTERISTIC, in_signature="a{sv}", out_signature="ay")
    def ReadValue(self, options):
        return dbus.Array(self.value, signature="y")

    @dbus.service.method(GATT_CHARACTERISTIC, in_signature="aya{sv}")
    def WriteValue(self, value, options):
        if self.on_write is None:
            raise dbus.exceptions.DBusException("org.bluez.Error.NotPermitted")
        self.on_write(bytes(value))


class Advertisement(dbus.service.Object):
    def __init__(self, bus, payload):
        self.path = "/org/pip/lab/advertisement"
        self.payload = payload
        super().__init__(bus, self.path)

    def properties(self):
        # BlueZ adds the Flags AD; with the service data that's 31 bytes.
        data = dbus.Dictionary({SERVICE_UUID: dbus.Array(self.payload, signature="y")}, signature="sv")
        # Every 200 ms, as Blip does. BlueZ's own 1.28 s is slow enough for a
        # Look around (30% listening for 8 s) to miss it about one time in nine.
        return {ADVERTISEMENT: {"Type": "peripheral", "ServiceData": data,
                                "MinInterval": dbus.UInt32(200), "MaxInterval": dbus.UInt32(200)}}

    @dbus.service.method(PROPERTIES, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        return self.properties()[ADVERTISEMENT]

    @dbus.service.method(ADVERTISEMENT)
    def Release(self):
        pass


def run_peripheral(bus, adapter_path, pip_id, profile):
    def hello(data):
        parsed = parse_profile(data)
        stamp = time.strftime("%H:%M:%S")
        if parsed is None or len(data) != 15:
            print(f"{stamp} hello with {len(data)} bytes that aren't a Blip profile", flush=True)
            raise dbus.exceptions.DBusException("org.bluez.Error.InvalidValueLength")
        print(f"{stamp} hello from {label(parsed[0])}: we've met (mutual)", flush=True)

    app = Application(bus)
    service = Service(bus, app.path + "/service0", SERVICE_UUID)
    service.characteristics = [
        Characteristic(bus, service, 0, PROFILE_UUID, ["read"], value=profile),
        Characteristic(bus, service, 1, HELLO_UUID, ["write"], on_write=hello),
    ]
    app.services = [service]
    advert = Advertisement(bus, service_data(pip_id, FLAG_DISCOVERABLE | FLAG_OPEN_TO_MEET))
    loop = GLib.MainLoop()

    def failed(what):
        def report(error):
            print(f"{what} failed: {error}", flush=True)
            loop.quit()
        return report

    adapter = bus.get_object(BLUEZ, adapter_path)
    dbus.Interface(adapter, PROPERTIES).Set("org.bluez.Adapter1", "Powered", dbus.Boolean(True))
    dbus.Interface(adapter, "org.bluez.GattManager1").RegisterApplication(
        app.path, {}, reply_handler=lambda: print("GATT service up (profile, hello)", flush=True),
        error_handler=failed("GATT registration"))
    dbus.Interface(adapter, "org.bluez.LEAdvertisingManager1").RegisterAdvertisement(
        advert.path, {}, reply_handler=lambda: print(f"advertising as {label(pip_id)}, Visible and open to meet",
                                                     flush=True),
        error_handler=failed("advertising"))
    try:
        loop.run()
    except KeyboardInterrupt:
        pass


def run_greet(bus, adapter_path, pip_id, profile, timeout):
    objects = dbus.Interface(bus.get_object(BLUEZ, "/"), OBJECT_MANAGER)
    adapter = dbus.Interface(bus.get_object(BLUEZ, adapter_path), "org.bluez.Adapter1")
    dbus.Interface(bus.get_object(BLUEZ, adapter_path), PROPERTIES).Set("org.bluez.Adapter1", "Powered",
                                                                       dbus.Boolean(True))
    adapter.SetDiscoveryFilter({"Transport": "le", "DuplicateData": dbus.Boolean(True)})
    adapter.StartDiscovery()
    print(f"looking for a Blip that is open to meet (up to {timeout} s), as {label(pip_id)}", flush=True)
    target = None
    deadline = time.time() + timeout
    try:
        while target is None and time.time() < deadline:
            for path, interfaces in objects.GetManagedObjects().items():
                device = interfaces.get("org.bluez.Device1")
                if device is None or not path.startswith(adapter_path) or "RSSI" not in device:
                    continue
                data = device.get("ServiceData", {}).get(SERVICE_UUID)
                parsed = parse_service_data(data) if data is not None else None
                if parsed and parsed[0] != pip_id and parsed[1] & FLAG_OPEN_TO_MEET:
                    target = (path, parsed[0])
                    break
            time.sleep(0.5)
    finally:
        adapter.StopDiscovery()
    if target is None:
        print("no Blip open to meet was heard (is Visible on in its Nearby tool?)", flush=True)
        return 1
    path, other = target
    print(f"found {label(other)}; connecting", flush=True)
    device = dbus.Interface(bus.get_object(BLUEZ, path), "org.bluez.Device1")
    props = dbus.Interface(bus.get_object(BLUEZ, path), PROPERTIES)
    started = time.time()
    device.Connect()
    try:
        while not props.Get("org.bluez.Device1", "ServicesResolved"):
            if time.time() - started > 15:
                print("its services never resolved", flush=True)
                return 1
            time.sleep(0.2)
        hello = None
        for char_path, interfaces in objects.GetManagedObjects().items():
            characteristic = interfaces.get(GATT_CHARACTERISTIC)
            if characteristic and char_path.startswith(path) and str(characteristic["UUID"]).lower() == HELLO_UUID:
                hello = dbus.Interface(bus.get_object(BLUEZ, char_path), GATT_CHARACTERISTIC)
        if hello is None:
            print("it has no hello characteristic (older firmware?)", flush=True)
            return 1
        try:
            hello.WriteValue(dbus.Array(profile, signature="y"), {"type": "request"})
        except dbus.exceptions.DBusException as error:
            print(f"it refused the hello: {error.get_dbus_name()}", flush=True)
            return 1
        print(f"said hello to {label(other)} in {time.time() - started:.1f} s: we've met (mutual)", flush=True)
        return 0
    finally:
        try:
            device.Disconnect()
        except dbus.exceptions.DBusException:
            pass


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mode", choices=["peripheral", "greet"])
    parser.add_argument("--timeout", type=int, default=30, help="greet: seconds to look for a Blip")
    args = parser.parse_args()
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    adapter_path = find_adapter(bus)
    pip_id = random.getrandbits(64) or 1
    profile = profile_bytes(pip_id, random.getrandbits(16), 2, FLAG_DISCOVERABLE | FLAG_OPEN_TO_MEET)
    if args.mode == "peripheral":
        run_peripheral(bus, adapter_path, pip_id, profile)
        return 0
    return run_greet(bus, adapter_path, pip_id, profile, args.timeout)


if __name__ == "__main__":
    sys.exit(main())
