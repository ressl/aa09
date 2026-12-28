"""Schema checks with the locally installed ESPHome Python package."""

import unittest

from components.stiebel_wwk_i2c import _validate_write_address
from components.stiebel_wwk_i2c.number import _validate_register_range

from esphome import config_validation as cv


class SchemaTests(unittest.TestCase):
    def test_write_address(self):
        for address in (2, 0x32, 0xFE):
            self.assertEqual(_validate_write_address(address), address)
        for address in (0, 1, 0x33, 0xFF, 256):
            with self.subTest(address=address), self.assertRaises(cv.Invalid):
                _validate_write_address(address)

    def test_number_range(self):
        for signed, low, high in ((True, -32768, 32767), (False, 0, 65535)):
            config = {"signed": signed, "scale": 0.5, "min_value": low / 2, "max_value": high / 2}
            self.assertEqual(_validate_register_range(config), config)
            for override in (
                {"scale": 0},
                {"scale": -1},
                {"scale": float("inf")},
                {"scale": float("nan")},
                {"min_value": (low - 1) / 2},
                {"max_value": (high + 1) / 2},
                {"min_value": 5, "max_value": 4},
            ):
                with self.subTest(override=override), self.assertRaises(cv.Invalid):
                    _validate_register_range({**config, **override})
