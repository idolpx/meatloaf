"""The timed IEC code that shares one region is called only where that region is loaded."""

import pathlib
import re
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
IMAGES = {
    "std": ("receiveIECByte", "transmitIECByte"),
    "jiffy": ("receiveJiffyByte", "transmitJiffyByte", "transmitJiffyBlock"),
    "host": ("endATNSequenceReceiveHost", "transmitIECByteHost", "receiveIECByteHost",
             "transmitJiffyByteHost", "receiveJiffyByteHost"),
    "fast": ("sendFastRequestHost", "countFastAnswerHost", "receiveFastBytesHost",
             "receiveBurstHost", "sendBurstHost"),
    "fastdev": ("receiveFastByte", "transmitFastByte"),
    "dolphin": ("transmitDolphinByte",),
}
IMAGE_OF = {name: image for image, names in IMAGES.items() for name in names}
MENTION = re.compile(r"\b(" + "|".join(IMAGE_OF) + r")\b")
DEFINITION = re.compile(r"(\w+)\((?:(\w+), *)?IECBusHandler::(" + "|".join(IMAGE_OF) + r")\)\(")
DECLARATION = re.compile(r"\bbool +(" + "|".join(IMAGE_OF) + r")\(")


def without_comments(text):
    """Comments and strings become blanks, line numbers stay."""
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"',
                  lambda m: re.sub(r"[^\n]", " ", m[0]), text, flags=re.S)


def body_of(text, start):
    """The span between the braces of the function that starts at start."""
    first = text.index("{", start)
    depth = 0
    for pos in range(first, len(text)):
        depth += {"{": 1, "}": -1}.get(text[pos], 0)
        if depth == 0:
            return first, pos
    raise ValueError("function without an end")


class ImageCalls(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.sources = {}
        for folder in ("lib", "src"):
            for path in sorted((REPO / folder).rglob("*")):
                if path.suffix in (".c", ".cpp", ".h", ".hpp"):
                    text = without_comments(path.read_text(errors="replace"))
                    if MENTION.search(text):
                        cls.sources[path.relative_to(REPO).as_posix()] = text

    def test_every_function_is_in_its_image(self):
        found = {}
        for text in self.sources.values():
            for macro, image, name in DEFINITION.findall(text):
                self.assertNotIn(name, found, "defined twice")
                found[name] = (macro, image)
        self.assertEqual(found, {name: ("IEC_IMAGE_CODE", image)
                                 for name, image in IMAGE_OF.items()})

    def test_calls_come_only_from_the_bus_task_and_the_host(self):
        elsewhere = []
        for path, text in self.sources.items():
            allowed = [m.span(3) for m in DEFINITION.finditer(text)]
            allowed += [m.span(1) for m in DECLARATION.finditer(text)]
            if path in ("lib/bus/iec/IECHost.cpp", "lib/bus/iec/IECHostFast.cpp"):
                continue
            if path == "lib/bus/iec/IECBusHandler.cpp":
                allowed.append(body_of(text, text.index("IECBusHandler::busPass()")))
            for m in MENTION.finditer(text):
                if not any(first <= m.start() < last for first, last in allowed):
                    elsewhere.append(f"{path}:{text.count(chr(10), 0, m.start()) + 1} {m[0]}")
        self.assertEqual(elsewhere, [])

    def test_image_and_call_follow_one_reading_of_the_flags(self):
        # The console can switch a protocol off while the device looks for data. A
        # second reading of the flags would then call into an image that is not loaded.
        text = self.sources["lib/bus/iec/IECBusHandler.cpp"]
        first, last = body_of(text, text.index("IECBusHandler::busPass()"))
        lines = [line.strip() for line in text[first:last].splitlines() if "m_flFlags" in line]
        self.assertEqual(lines, ["const uint8_t protocol = m_currentDevice->m_flFlags;"] * 2)

    def test_the_bus_task_is_out_only_after_the_devices_ran(self):
        # A device's task() can run a whole fast loader session on the bus.
        text = self.sources["lib/bus/iec/IECBusHandler.cpp"]
        first, last = body_of(text, text.index("IECBusHandler::task()"))
        task = text[first:last]
        self.assertLess(task.index("->task()"), task.index("leaveBus()"))


IEC = REPO / "lib" / "bus" / "iec"
FUNCTION = re.compile(
    r"^(?=[A-Za-z_])[^\n;{}=#]*?"
    r"(?:\b[A-Z0-9_]+\((?:(?P<image>\w+), *)?(?P<m1>\w+::)?(?P<n1>\w+)\)|\b(?P<m2>\w+::)?(?P<n2>\w+))"
    r" *\([^;{}]*\)\s*(?=\{)", re.M)
WRAPPER = re.compile(r"#define (\w+)\(name\) IEC_IMAGE_CODE\((\w+), name\)")
LOAD = re.compile(r"(?:m_bus\.)?m_region\.load\((?:IECImage::)?(\w+)")


def loaded(before):
    """The image that is loaded on every way through this text, if one is."""
    loads = list(LOAD.finditer(before))
    if not loads or before[:loads[-1].start()].rstrip()[-1] not in "{};":
        return None                        # none, or under an if without braces
    depth = 0
    for char in before[loads[-1].end():]:
        depth += {"{": 1, "}": -1}.get(char, 0)
        if depth < 0:
            return None                    # in a block that ended before the call
    return loads[-1][1]


def listed_images():
    """{section: enum value} from iec_image.h, in order."""
    text = (IEC / "iec_image.h").read_text()
    return {section: value for value, section in re.findall(r"^  X\((\w+), +(\w+), ", text, re.M)}


class Function:
    def __init__(self, path, match, text, wrappers):
        self.path, self.name = path, match["n1"] or match["n2"]
        self.member = bool(match["m1"] or match["m2"])
        self.image = match["image"] or wrappers.get(match[0].split("(")[0].split()[-1])
        first, last = body_of(text, match.end())
        self.body = text[first:last]


class LoaderSessions(unittest.TestCase):
    """Each way from outside to a loader's timed code loads its image first."""

    # They load by the loader or protocol in use, see loaderImage() and iecTransferImage()
    LOAD_BY_ID = {
        "handleFastLoadProtocols": ("epyx", "fc3", "ar6", "hypraload", "turbodisk"),
        "busPass": ("std", "jiffy", "fastdev", "dolphin"),
        # Loaded under the same ok that the call needs, or by burstBegin()
        "readFileFast": ("fast",),
        "burstLoad": ("fast",),
        "burstRead": ("fast",),
        "burstWrite": ("fast",),
    }

    @classmethod
    def setUpClass(cls):
        cls.images = listed_images()
        cls.functions = []
        for path in sorted(IEC.rglob("*.cpp")):
            if path.name.startswith("IECHost") and path.name != "IECHostFast.cpp":
                continue
            text = without_comments(path.read_text(errors="replace"))
            wrappers = dict(WRAPPER.findall(text))
            cls.functions += [Function(path.name, m, text, wrappers) for m in FUNCTION.finditer(text)]

    def calls(self, function):
        """(caller, text before the call) for each call of the function."""
        pattern = re.compile(rf"\b{function.name}\s*\(")
        for caller in self.functions:
            if caller is not function and (function.member or caller.path == function.path):
                for m in pattern.finditer(caller.body):
                    yield caller, caller.body[:m.start()]

    def not_loaded(self, function, image, seen):
        """The ways to the function on which nothing loads the image."""
        ways = []
        callers = list(self.calls(function))
        if not callers:
            return [function.name]
        for caller, before in callers:
            if caller.image:
                if caller.image != image:
                    ways.append(f"{caller.name} (image {caller.image}) > {function.name}")
            elif loaded(before) == self.images[image]:
                pass
            elif image in self.LOAD_BY_ID.get(caller.name, ()):
                pass
            elif caller not in seen:
                seen.add(caller)
                ways += [f"{way} > {function.name}" for way in self.not_loaded(caller, image, seen)]
        return ways

    def test_the_linker_script_has_the_same_images(self):
        script = (IEC / "iec_overlay.ld").read_text()
        for pattern in (r"^ *\.iec_img\.(\w+) *\{ \*\(\.iram1\.iec_img_\1\.literal +\.iram1\.iec_img_\1\)",
                        r"^NOCROSSREFS_TO\(\.iec_img\.(\w+) *\.iram0\.text\)",
                        r"^ASSERT\(SIZEOF\(\.iec_img\.(\w+) *\) <= 4096, "):
            self.assertEqual(re.findall(pattern, script, re.M), list(self.images))

    def test_every_image_has_code_and_every_code_an_image(self):
        self.assertEqual({f.image for f in self.functions if f.image} | {"host"}, set(self.images))

    def test_loaded_needs_the_last_load_on_every_way(self):
        load = "{ m_region.load(IECImage::A);"
        self.assertEqual(loaded(load + " if( x ) { "), "A")
        for text in ("{", load + " m_region.load(IECImage::B);", "{ if( x ) m_region.load(IECImage::A);",
                     "{ if( x ) " + load + " }", load + " m_region.load(other);"):
            self.assertNotEqual(loaded(text), "A", text)

    def test_the_image_of_each_loader(self):
        text = without_comments((IEC / "IECBusHandler.cpp").read_text())
        first, last = body_of(text, text.index("static IECImage loaderImage("))
        pairs = re.findall(r"case IEC_FP_(\w+): *return IECImage::(\w+);", text[first:last])
        self.assertEqual([(loader.lower(), value) for loader, value in pairs],
                         [(image, self.images[image]) for image in self.LOAD_BY_ID["handleFastLoadProtocols"]])

    def test_no_way_to_timed_code_without_its_image(self):
        timed = [f for f in self.functions if f.image and f.image != "host"]
        self.assertGreater(len(timed), 80)
        ways = [f"{f.path}: {way}" for f in timed for way in self.not_loaded(f, f.image, set())]
        self.assertEqual(sorted(set(ways)), [])


if __name__ == "__main__":
    unittest.main()
