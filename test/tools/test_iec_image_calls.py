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


if __name__ == "__main__":
    unittest.main()
