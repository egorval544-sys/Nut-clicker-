#!/usr/bin/env python3
"""Поддельный BlueZ для автотеста Мопстуза.

Притворяется службой org.bluez на шине из DBUS_SYSTEM_BUS_ADDRESS: адаптер hci0,
несколько сопряжённых устройств и ещё пачка, которая «находится» при поиске.
Сопряжение по-настоящему ходит в агента клиента (RequestConfirmation,
RequestPinCode, DisplayPasskey, ...), поэтому проверяется весь путь целиком.

Управление для теста — интерфейс org.pugtooth.Fake на объекте «/».
Нужны python3-dbus и python3-gi.
"""

import sys

import dbus
import dbus.exceptions
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

OM = "org.freedesktop.DBus.ObjectManager"
PROPS = "org.freedesktop.DBus.Properties"
ADAPTER = "org.bluez.Adapter1"
DEVICE = "org.bluez.Device1"
BATTERY = "org.bluez.Battery1"
AGENT_MANAGER = "org.bluez.AgentManager1"
AGENT = "org.bluez.Agent1"
FAKE = "org.pugtooth.Fake"
HCI0 = "/org/bluez/hci0"

WRITABLE = {ADAPTER: {"Powered", "Alias", "Discoverable", "Pairable"}, DEVICE: {"Trusted", "Alias", "Blocked"}}

dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SystemBus()
objects = {}        # path -> Obj
agents = {}         # path -> (sender, capability)
busname = None


def error(name, text):
    return dbus.exceptions.DBusException(text, name=name)


def later(ms, fn, *args):
    def run():
        fn(*args)
        return False
    GLib.timeout_add(ms, run)


class Obj(dbus.service.Object):
    def __init__(self, path, ifaces):
        super().__init__(bus, path)
        self.path = path
        self.props = ifaces

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        try:
            return self.props[iface][name]
        except KeyError:
            raise error("org.freedesktop.DBus.Error.InvalidArgs", "No such property " + name)

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return self.props.get(iface, {})

    @dbus.service.method(PROPS, in_signature="ssv", out_signature="")
    def Set(self, iface, name, value):
        if name not in WRITABLE.get(iface, ()):
            raise error("org.freedesktop.DBus.Error.PropertyReadOnly", name + " is read-only")
        self.on_set(iface, name, value)

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass

    def on_set(self, iface, name, value):
        self.set(iface, name, value)

    def set(self, iface, name, value):
        self.props[iface][name] = value
        self.PropertiesChanged(iface, {name: value}, [])

    def drop(self, iface, name):
        if name in self.props.get(iface, {}):
            del self.props[iface][name]
            self.PropertiesChanged(iface, {}, [name])


class Root(dbus.service.Object):
    def __init__(self):
        super().__init__(bus, "/")

    @dbus.service.method(OM, in_signature="", out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return {dbus.ObjectPath(p): o.props for p, o in objects.items()}

    @dbus.service.signal(OM, signature="oa{sa{sv}}")
    def InterfacesAdded(self, path, ifaces):
        pass

    @dbus.service.signal(OM, signature="oas")
    def InterfacesRemoved(self, path, ifaces):
        pass

    # ---- управление для теста ----
    @dbus.service.method(FAKE, in_signature="ssv", out_signature="")
    def SetDeviceProp(self, address, name, value):
        dev = device_by_address(address)
        dev.set(BATTERY if name == "Percentage" else DEVICE, name, value)

    @dbus.service.method(FAKE, in_signature="", out_signature="a(sss)")
    def Agents(self):
        return [(s, p, c) for p, (s, c) in agents.items()]

    @dbus.service.method(FAKE, in_signature="", out_signature="")
    def Restart(self):
        later(50, restart)

    @dbus.service.method(FAKE, in_signature="", out_signature="")
    def Quit(self):
        later(50, loop.quit)


class AgentManager(Obj):
    def __init__(self):
        super().__init__("/org/bluez", {AGENT_MANAGER: {}})

    @dbus.service.method(AGENT_MANAGER, in_signature="os", out_signature="", sender_keyword="sender")
    def RegisterAgent(self, path, capability, sender=None):
        if path in agents and agents[path][0] == sender:
            raise error("org.bluez.Error.AlreadyExists", "Already Exists")
        agents[str(path)] = (str(sender), str(capability))

    @dbus.service.method(AGENT_MANAGER, in_signature="o", out_signature="")
    def UnregisterAgent(self, path):
        agents.pop(str(path), None)

    @dbus.service.method(AGENT_MANAGER, in_signature="o", out_signature="")
    def RequestDefaultAgent(self, path):
        pass


class Adapter(Obj):
    def __init__(self):
        super().__init__(HCI0, {ADAPTER: {
            "Address": dbus.String("50:55:47:00:00:01"),
            "AddressType": dbus.String("public"),
            "Name": dbus.String("pug-pc"),
            "Alias": dbus.String("Мопс-ПК"),
            "Class": dbus.UInt32(0x6C010C),
            "Powered": dbus.Boolean(True),
            "PowerState": dbus.String("on"),
            "Discoverable": dbus.Boolean(False),
            "Pairable": dbus.Boolean(True),
            "Discovering": dbus.Boolean(False),
            "UUIDs": dbus.Array(["0000110e-0000-1000-8000-00805f9b34fb"], signature="s"),
            "Modalias": dbus.String("usb:v1D6Bp0246d0548"),
        }})

    @property
    def powered(self):
        return bool(self.props[ADAPTER]["Powered"])

    def on_set(self, iface, name, value):
        if name != "Powered":
            return self.set(iface, name, value)
        if bool(value) == self.powered:
            return
        if not value:
            self.set(ADAPTER, "Discovering", dbus.Boolean(False))
            for dev in devices():
                if dev.props[DEVICE]["Connected"]:
                    dev.set(DEVICE, "Connected", dbus.Boolean(False))
                dev.drop(DEVICE, "RSSI")
        self.set(ADAPTER, "PowerState", dbus.String("on" if value else "off"))
        self.set(ADAPTER, "Powered", dbus.Boolean(bool(value)))

    @dbus.service.method(ADAPTER, in_signature="", out_signature="")
    def StartDiscovery(self):
        if not self.powered:
            raise error("org.bluez.Error.NotReady", "Resource Not Ready")
        if self.props[ADAPTER]["Discovering"]:
            raise error("org.bluez.Error.InProgress", "Operation already in progress")
        self.set(ADAPTER, "Discovering", dbus.Boolean(True))
        later(150, reveal_nearby)

    @dbus.service.method(ADAPTER, in_signature="", out_signature="")
    def StopDiscovery(self):
        if not self.props[ADAPTER]["Discovering"]:
            raise error("org.bluez.Error.Failed", "No discovery started")
        self.set(ADAPTER, "Discovering", dbus.Boolean(False))
        for dev in devices():
            dev.drop(DEVICE, "RSSI")

    @dbus.service.method(ADAPTER, in_signature="o", out_signature="")
    def RemoveDevice(self, path):
        dev = objects.get(str(path))
        if not isinstance(dev, Device):
            raise error("org.bluez.Error.DoesNotExist", "Does Not Exist")
        remove_object(dev)


class Device(Obj):
    def __init__(self, address, name, cls=None, appearance=None, random=False, paired=False, connected=False,
                 battery=None, flow="justworks", rssi=-60, profile_unavailable=False):
        path = HCI0 + "/dev_" + address.replace(":", "_")
        props = {
            "Address": dbus.String(address),
            "AddressType": dbus.String("random" if random else "public"),
            "Alias": dbus.String(name if name else address.replace(":", "-")),
            "Paired": dbus.Boolean(paired),
            "Bonded": dbus.Boolean(paired),
            "Trusted": dbus.Boolean(paired),
            "Blocked": dbus.Boolean(False),
            "Connected": dbus.Boolean(connected),
            "LegacyPairing": dbus.Boolean(False),
            "Adapter": dbus.ObjectPath(HCI0),
            "ServicesResolved": dbus.Boolean(connected),
            "UUIDs": dbus.Array([], signature="s"),
            "ManufacturerData": dbus.Dictionary({dbus.UInt16(0x004C): dbus.Array([dbus.Byte(1)], signature="y")},
                                                signature="qv"),
        }
        if name:
            props["Name"] = dbus.String(name)
        if cls is not None:
            props["Class"] = dbus.UInt32(cls)
        if appearance is not None:
            props["Appearance"] = dbus.UInt16(appearance)
        if not paired:
            props["RSSI"] = dbus.Int16(rssi)
        ifaces = {DEVICE: props}
        if battery is not None:
            ifaces[BATTERY] = {"Percentage": dbus.Byte(battery)}
        self.flow = flow
        self.profile_unavailable = profile_unavailable
        self.pairing = None   # {"ok", "err", "canceled"} пока идёт сопряжение
        super().__init__(path, ifaces)

    def agent(self):
        if not agents:
            return None
        path, (sender, _cap) = next(iter(agents.items()))
        return bus.get_object(sender, path, introspect=False)

    # ---- сопряжение ----
    @dbus.service.method(DEVICE, in_signature="", out_signature="", async_callbacks=("ok", "err"))
    def Pair(self, ok, err):
        if not adapter.powered:
            return err(error("org.bluez.Error.NotReady", "Resource Not Ready"))
        if self.props[DEVICE]["Paired"]:
            return err(error("org.bluez.Error.AlreadyExists", "Already Exists"))
        if self.pairing:
            return err(error("org.bluez.Error.InProgress", "In Progress"))
        agent = self.agent()
        if agent is None and self.flow not in ("justworks", "fail"):
            return err(error("org.bluez.Error.AuthenticationFailed", "No agent"))
        state = {"ok": ok, "err": err, "canceled": False}
        self.pairing = state
        me = dbus.ObjectPath(self.path)

        def done(e=None):
            if self.pairing is not state:
                return
            self.pairing = None
            if e is not None:
                return err(e)
            self.set(DEVICE, "Connected", dbus.Boolean(True))   # канал поднят на время сопряжения
            self.set(DEVICE, "Paired", dbus.Boolean(True))
            self.set(DEVICE, "Bonded", dbus.Boolean(True))
            ok()

        def agent_failed(e):
            name = e.get_dbus_name()
            if name == "org.bluez.Error.Rejected":
                done(error("org.bluez.Error.AuthenticationRejected", "Authentication Rejected"))
            elif name == "org.bluez.Error.Canceled":
                done(error("org.bluez.Error.AuthenticationCanceled", "Authentication Canceled"))
            else:
                done(error("org.bluez.Error.AuthenticationFailed", "Authentication Failed"))

        def call(method, *args, check=None):
            def reply(*values):
                if check is not None and not check(*values):
                    return done(error("org.bluez.Error.AuthenticationFailed", "Authentication Failed"))
                done()
            getattr(agent, method)(*args, dbus_interface=AGENT, reply_handler=reply,
                                   error_handler=agent_failed, timeout=60)

        flow = self.flow
        if flow == "justworks":
            later(150, done)
        elif flow == "fail":
            later(150, done, error("org.bluez.Error.ConnectionAttemptFailed", "Page Timeout"))
        elif flow in ("confirm", "slow"):
            call("RequestConfirmation", me, dbus.UInt32(123456))
        elif flow == "pin":
            call("RequestPinCode", me, check=lambda pin: str(pin) == "0000")
        elif flow == "passkey":
            call("RequestPasskey", me, check=lambda key: int(key) == 123456)
        elif flow == "authorize":
            call("RequestAuthorization", me)
        elif flow == "display":
            def show(entered):
                if self.pairing is state:
                    agent.DisplayPasskey(me, dbus.UInt32(654321), dbus.UInt16(entered), dbus_interface=AGENT,
                                         reply_handler=lambda: None, error_handler=lambda e: None)
            show(0)
            later(250, show, 3)
            later(500, show, 6)
            later(800, done)

    @dbus.service.method(DEVICE, in_signature="", out_signature="")
    def CancelPairing(self):
        state = self.pairing
        if not state:
            raise error("org.bluez.Error.DoesNotExist", "Does Not Exist")
        self.pairing = None
        agent = self.agent()
        if agent is not None:
            agent.Cancel(dbus_interface=AGENT, reply_handler=lambda: None, error_handler=lambda e: None)
        state["err"](error("org.bluez.Error.AuthenticationCanceled", "Authentication Canceled"))

    # ---- подключение ----
    @dbus.service.method(DEVICE, in_signature="", out_signature="", async_callbacks=("ok", "err"))
    def Connect(self, ok, err):
        if not adapter.powered:
            return err(error("org.bluez.Error.NotReady", "Resource Not Ready"))
        if self.profile_unavailable:
            return err(error("org.bluez.Error.Failed", "br-connection-profile-unavailable"))
        if self.props[DEVICE]["Connected"] and self.props[DEVICE]["ServicesResolved"]:
            return err(error("org.bluez.Error.AlreadyConnected", "Already Connected"))

        def finish():
            self.set(DEVICE, "Connected", dbus.Boolean(True))
            self.set(DEVICE, "ServicesResolved", dbus.Boolean(True))
            ok()
        later(120, finish)

    @dbus.service.method(DEVICE, in_signature="", out_signature="")
    def Disconnect(self):
        if not self.props[DEVICE]["Connected"]:
            raise error("org.bluez.Error.NotConnected", "Not Connected")
        self.set(DEVICE, "ServicesResolved", dbus.Boolean(False))
        self.set(DEVICE, "Connected", dbus.Boolean(False))


def devices():
    return [o for o in objects.values() if isinstance(o, Device)]


def device_by_address(address):
    for dev in devices():
        if dev.props[DEVICE]["Address"] == address:
            return dev
    raise error("org.bluez.Error.DoesNotExist", "No device " + address)


def add_object(obj):
    objects[obj.path] = obj
    root.InterfacesAdded(dbus.ObjectPath(obj.path), obj.props)


def remove_object(obj):
    objects.pop(obj.path, None)
    root.InterfacesRemoved(dbus.ObjectPath(obj.path), list(obj.props.keys()))
    obj.remove_from_connection()


NEARBY = [
    dict(address="BB:00:00:00:00:01", name="Телефон хозяина", cls=0x5A020C, flow="confirm", rssi=-52),
    dict(address="BB:00:00:00:00:02", name="Старая мышь", cls=0x002580, flow="pin", rssi=-64),
    dict(address="BB:00:00:00:00:03", name="Клавиатура «Лапки»", cls=0x002540, flow="display", rssi=-48),
    dict(address="BB:00:00:00:00:04", name="Часы «Ошейник»", appearance=0x00C1, random=True, flow="confirm", rssi=-80),
    dict(address="BB:00:00:00:00:05", name="Колонка «Гав»", cls=0x240414, flow="authorize", rssi=-70),
    dict(address="BB:00:00:00:00:06", name="Пульт", cls=0x000000, flow="fail", rssi=-88),
    dict(address="BB:00:00:00:00:07", name="Медленная клавиатура", cls=0x002540, flow="slow", rssi=-60),
    dict(address="BB:00:00:00:00:08", name="", flow="justworks", random=True, rssi=-91),
    dict(address="BB:00:00:00:00:0A", name="Геймпад «Пуговка»", appearance=0x03C4, random=True, flow="passkey", rssi=-58),
]


def reveal_nearby():
    for spec in NEARBY:
        path = HCI0 + "/dev_" + spec["address"].replace(":", "_")
        if path not in objects and adapter.props[ADAPTER]["Discovering"]:
            add_object(Device(**spec))
        elif path in objects and "RSSI" not in objects[path].props[DEVICE]:
            objects[path].set(DEVICE, "RSSI", dbus.Int16(spec["rssi"]))


def restart():
    """Как будто bluetoothd перезапустили: имя пропадает с шины и возвращается."""
    global busname
    agents.clear()
    busname = None  # освобождает org.bluez

    def back():
        global busname
        busname = dbus.service.BusName("org.bluez", bus)
    later(400, back)


root = Root()
objects["/org/bluez"] = AgentManager()
adapter = Adapter()
objects[HCI0] = adapter
for d in [
    Device("AA:00:00:00:00:01", "Клава K380", cls=0x002540, paired=True, connected=True, battery=76),
    Device("AA:00:00:00:00:02", "Наушники «Мопсоны»", cls=0x240404, paired=True, battery=52),
    Device("AA:00:00:00:00:09", "Колонка без звука", cls=0x240414, paired=True, profile_unavailable=True),
]:
    objects[d.path] = d

busname = dbus.service.BusName("org.bluez", bus)
loop = GLib.MainLoop()
print("fake-bluez: ready", flush=True)
loop.run()
sys.exit(0)
