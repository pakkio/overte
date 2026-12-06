# overte.py: what Python entity scripts get from "import overte".
# It is loaded by python.js, which provides the built-ins _overte_instance and _overte_call.
# Distributed under the Apache License, Version 2.0.

import math

_ID = _overte_instance()


def _native(name, *args):
    return _overte_call(_ID, name, *args)


# ---------------------------------------------------------------------------
# Vec3 and Color
# ---------------------------------------------------------------------------
class Vec3(object):
    def __init__(self, x=0, y=0, z=0):
        self.x = x
        self.y = y
        self.z = z

    def __add__(self, other):
        return Vec3(self.x + other.x, self.y + other.y, self.z + other.z)

    def __sub__(self, other):
        return Vec3(self.x - other.x, self.y - other.y, self.z - other.z)

    def __mul__(self, number):
        return Vec3(self.x * number, self.y * number, self.z * number)

    def __rmul__(self, number):
        return self.__mul__(number)

    def __neg__(self):
        return self.__mul__(-1)

    def __eq__(self, other):
        return isinstance(other, Vec3) and self.x == other.x and self.y == other.y and self.z == other.z

    def __repr__(self):
        return "Vec3(%.2f, %.2f, %.2f)" % (self.x, self.y, self.z)

    def length(self):
        return math.sqrt(self.x * self.x + self.y * self.y + self.z * self.z)

    def distance(self, other):
        return (self - other).length()

    def to_dict(self):
        return {"x": self.x, "y": self.y, "z": self.z}


class Color(object):
    def __init__(self, red=255, green=255, blue=255):
        self.red = red
        self.green = green
        self.blue = blue

    def __repr__(self):
        return "Color(%d, %d, %d)" % (self.red, self.green, self.blue)

    def to_dict(self):
        return {"red": self.red, "green": self.green, "blue": self.blue}


Color.RED = Color(255, 0, 0)
Color.GREEN = Color(0, 255, 0)
Color.BLUE = Color(0, 0, 255)
Color.WHITE = Color(255, 255, 255)
Color.YELLOW = Color(255, 220, 0)


def _plain(value):
    # Vec3 and Color objects, also nested ones, become dictionaries.
    if isinstance(value, (Vec3, Color)):
        return value.to_dict()
    if isinstance(value, dict):
        return dict((key, _plain(item)) for key, item in value.items())
    if isinstance(value, (list, tuple)):
        return [_plain(item) for item in value]
    return value


def _vec(value):
    if value is not None:
        return Vec3(value["x"], value["y"], value["z"])
    return None


# ---------------------------------------------------------------------------
# Entity
# ---------------------------------------------------------------------------
class Entity(object):
    def __init__(self, entity_id=None):
        self.id = entity_id if entity_id is not None else _native("self_id")

    def __eq__(self, other):
        return isinstance(other, Entity) and self.id == other.id

    def __repr__(self):
        return "Entity(%s)" % self.id

    @staticmethod
    def create(**properties):
        return Entity(_native("create", _plain(properties)))

    def get(self, name):
        return _native("get", self.id, name)

    def set(self, **properties):
        _native("set", self.id, _plain(properties))

    def say(self, text):
        _native("say", self.id, str(text))

    def delete(self):
        _native("remove", self.id)

    def name(self):
        return self.get("name")

    def position(self):
        return _vec(self.get("position"))

    def size(self):
        return _vec(self.get("dimensions"))

    def set_position(self, position):
        self.set(position=position)

    def set_size(self, size):
        self.set(dimensions=size)

    def set_color(self, color):
        self.set(color=color)

    def set_text(self, text):
        self.set(text=str(text))

    def move(self, offset):
        self.set_position(self.position() + offset)


# ---------------------------------------------------------------------------
# Timer
# ---------------------------------------------------------------------------
_timers = {}
_counter = [0]


def _next_key(prefix):
    _counter[0] += 1
    return prefix + str(_counter[0])


class Timer(object):
    def __init__(self, seconds, callback, repeats=False):
        self.key = _next_key("t")
        self.callback = callback
        self.repeats = repeats
        _timers[self.key] = self
        _native("start_timer", self.key, seconds, repeats)

    def cancel(self):
        _timers.pop(self.key, None)
        _native("stop_timer", self.key)


def after(seconds, callback):
    return Timer(seconds, callback, False)


def every(seconds, callback):
    return Timer(seconds, callback, True)


# ---------------------------------------------------------------------------
# Events
# ---------------------------------------------------------------------------
_EVENTS = ["load", "touch", "release", "enter", "leave", "hover", "unhover", "collision", "update", "unload"]
# These handlers receive the entity and a second value (the avatar's name, or the other entity's id).
_WITH_ENTITY = ["touch", "release", "enter", "leave", "hover", "unhover", "collision"]
_handlers = dict((event, []) for event in _EVENTS)
_signals = {}
_touches = [0]


def on(event, callback):
    if event not in _handlers:
        raise ValueError("unknown event: " + str(event))
    _handlers[event].append(callback)
    if event == "update":
        _native("want_update")
    return callback


def on_touch(callback):
    return on("touch", callback)


def _dispatch(event, argument, extra):
    if event == "signal":
        if argument in _signals:
            _signals[argument](*_wrap(extra or []))
        return
    if event == "timer":
        timer = _timers.get(argument)
        if timer is not None:
            if not timer.repeats:
                _timers.pop(argument, None)
            timer.callback(timer)
        return
    if event == "touch":
        _touches[0] += 1
    for callback in list(_handlers[event]):
        if event in _WITH_ENTITY:
            callback(self_entity(), argument)
        elif event == "update":
            callback(argument)
        else:
            callback()


# ---------------------------------------------------------------------------
# Behaviour: subclass it, define the on_... methods you need, then call
# overte.run(YourClass).
# ---------------------------------------------------------------------------
class Behaviour(object):
    def __init__(self, entity):
        self.entity = entity


def _bind(event, method):
    if event in _WITH_ENTITY:
        on(event, lambda entity, value: method(value))
    else:
        on(event, method)


def run(cls, *args):
    instance = cls(self_entity(), *args)
    for event in _EVENTS:
        method = getattr(instance, "on_" + event, None)
        if method is not None:
            _bind(event, method)
    return instance


# ---------------------------------------------------------------------------
# Helpers and the rest of the JavaScript API, for example:
#   overte.call("Entities.findEntities", overte.avatar_position(), 5)
#   overte.get("MyAvatar.scale")
#   overte.connect("Messages.messageReceived", handler)
# ---------------------------------------------------------------------------
def self_entity():
    # The entity running this script, or None for a client script.
    entity_id = _native("self_id")
    return None if entity_id is None else Entity(entity_id)


def who():
    return _native("who")


def avatar_position():
    return _vec(_native("avatar_position"))


def count():
    return _touches[0]


def _register_callback(callback):
    key = _next_key("s")
    _signals[key] = callback
    return key


class JSObject(object):
    # A reference to a JavaScript object: use it like in JavaScript.
    #   socket = overte.new("WebSocket", "ws://localhost:9000")
    #   socket.onmessage = on_message
    #   socket.send("hello")
    def __init__(self, handle):
        self.__dict__["_handle"] = handle

    def __getattr__(self, name):
        handle = self.__dict__["_handle"]
        member = _native("object_get", handle, name)
        if isinstance(member, dict) and member.get("__method__"):
            return lambda *args: _wrap(_native("object_call", handle, name, [_argument(a) for a in args]))
        if isinstance(member, dict) and member.get("__signal__"):
            return Signal(handle, name)
        return _wrap(member)

    def __setattr__(self, name, value):
        _native("object_set", self.__dict__["_handle"], name, _argument(value))


class Signal(object):
    def __init__(self, handle, name):
        self.handle = handle
        self.name = name

    def connect(self, callback):
        _native("object_connect", self.handle, self.name, _register_callback(callback))


def _wrap(value):
    # Turns the references in a result into JSObjects.
    if isinstance(value, dict):
        if "__object__" in value:
            return JSObject(value["__object__"])
        return dict((key, _wrap(item)) for key, item in value.items())
    if isinstance(value, list):
        return [_wrap(item) for item in value]
    return value


def _argument(value):
    # Like _plain, but functions become markers that bridge.js turns into JavaScript callbacks.
    if isinstance(value, JSObject):
        return {"__object__": value.__dict__["_handle"]}
    if callable(value):
        return {"__callback__": _register_callback(value)}
    if isinstance(value, dict):
        return dict((key, _argument(item)) for key, item in value.items())
    if isinstance(value, (list, tuple)):
        return [_argument(item) for item in value]
    return _plain(value)


def call(path, *args):
    return _wrap(_native("api_call", path, [_argument(arg) for arg in args]))


def new(path, *args):
    return _wrap(_native("api_new", path, [_argument(arg) for arg in args]))


def js_object(path):
    return _wrap(_native("api_object", path))


def _print(*args):
    _native("log", " ".join([str(arg) for arg in args]))


def get(path):
    return _wrap(_native("api_get", path))


def set(path, value):
    _native("api_set", path, _argument(value))


def connect(path, callback):
    _native("api_connect", path, _register_callback(callback))


_native("register", _dispatch)
