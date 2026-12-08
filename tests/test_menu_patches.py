import hashlib
import struct
import tempfile
import unittest
from pathlib import Path

from paths import ROOT  # noqa: F401  (puts scripts/ on the path)
import menu_patches

MENU = (b'<Screen>\n    <Slider name="Eliminations" global="NumberOfEliminations">\n'
        b'      <Values minSlide="50" maxSlide="600" default="200" incSlide="25"></Values>\n</Screen>\n')


LIGHT = (b'<?xml version="1.0" encoding="UTF-8"?>\r\n<EngineLightData>\r\n\t<Distance>1.2f</Distance>\r\n'
         b'\t<Radius>2.0f</Radius>\r\n</EngineLightData>\r\n')


def archive(path, data, compressed=False, names=(menu_patches.MENU,)):
    """A PSARC 1.4 archive (64 KiB blocks) that holds one file under each name (the racebox menu by default)."""
    block, entry_size = 65536, 30
    toc_len = 32 + entry_size * len(names) + 2
    entries = b''.join(hashlib.md5(name.upper().encode()).digest() + struct.pack('>I', 0)
                       + len(data).to_bytes(5, 'big') + (toc_len).to_bytes(5, 'big') for name in names)
    sizes = struct.pack('>H', len(data) - 1 if compressed else len(data))
    head = struct.pack('>4sHH4sIIIII', b'PSAR', 1, 4, b'zlib', toc_len, entry_size, len(names), block, 0)
    path.write_bytes(head + entries + sizes + data)


def light(ship):
    return menu_patches.ENGINE_LIGHT.format(ship)


class MenuPatchTests(unittest.TestCase):
    def test_eliminator_slider_goes_to_2000_in_the_same_bytes(self):
        with tempfile.TemporaryDirectory() as folder:
            archive(Path(folder) / 'data09.psarc', MENU)
            [(guest, offset, old, new)] = menu_patches.eliminator_patches(folder)
            self.assertEqual(guest, '/app0/data09.psarc')
            self.assertEqual(len(old), len(new))
            raw = (Path(folder) / 'data09.psarc').read_bytes()
            self.assertEqual(raw[offset:offset + len(old)], old)
            patched = raw[:offset] + new + raw[offset + len(new):]
            self.assertIn(b'\n   <Slider name="Eliminations"', patched)
            self.assertIn(b'maxSlide="2000" default="200"', patched)

    def test_limit_takes_one_indentation_space_per_extra_digit(self):
        with tempfile.TemporaryDirectory() as folder:
            archive(Path(folder) / 'data09.psarc', MENU)
            [(_g, _o, old, new)] = menu_patches.eliminator_patches(folder, 750)
            self.assertEqual((len(old), new), (len(new), old.replace(b'"600"', b'"750"')))
            [(_g, _o, old, new)] = menu_patches.eliminator_patches(folder, 5000)
            self.assertEqual(new, old[1:].replace(b'"600"', b'"5000"'))
            [(_g, _o, old, new)] = menu_patches.eliminator_patches(folder, 12000)
            self.assertEqual(new, old[2:].replace(b'"600"', b'"12000"'))
            self.assertEqual(menu_patches.eliminator_patches(folder, 600), [])

    def test_compressed_or_missing_menus_are_left_alone(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(menu_patches.eliminator_patches(folder), [])
            archive(Path(folder) / 'data09.psarc', MENU, compressed=True)
            self.assertEqual(menu_patches.eliminator_patches(folder), [])

    def test_strong_engine_light_radius_becomes_half_once_per_stored_file(self):
        with tempfile.TemporaryDirectory() as folder:
            archive(Path(folder) / 'data01.psarc', LIGHT, names=(light('egx_c1'), light('egx_n1')))
            [(guest, offset, old, new)] = menu_patches.engine_light_patches(folder)
            self.assertEqual((guest, len(old)), ('/app0/data01.psarc', len(new)))
            raw = (Path(folder) / 'data01.psarc').read_bytes()
            self.assertEqual(raw[offset:offset + len(old)], old)
            patched = raw[:offset] + new + raw[offset + len(new):]
            self.assertTrue(patched.endswith(LIGHT.replace(b'<Radius>2.0f', b'<Radius>0.5f')))

    def test_other_engine_lights_are_left_alone(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(menu_patches.engine_light_patches(folder), [])
            archive(Path(folder) / 'data01.psarc', LIGHT, names=(light('feisar'),))
            self.assertEqual(menu_patches.engine_light_patches(folder), [])
            archive(Path(folder) / 'data01.psarc', LIGHT.replace(b'2.0f', b'1.0f'), names=(light('egx'),))
            self.assertEqual(menu_patches.engine_light_patches(folder), [])
            archive(Path(folder) / 'data01.psarc', LIGHT, compressed=True, names=(light('egx'),))
            self.assertEqual(menu_patches.engine_light_patches(folder), [])


if __name__ == '__main__':
    unittest.main()
