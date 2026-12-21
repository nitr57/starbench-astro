# SPDX-License-Identifier: GPL-3.0-or-later

"""Fixtures of the Python tests; the helpers are in support.py."""

import pytest

import starbench
from support import device_indices, validation_mode

# No test finds a real external tool by itself; tests of the bridges use the fake tool.
starbench.set_external_tool_discovery(False)


@pytest.fixture(autouse=True, scope="session")
def licence_acceptances(tmp_path_factory):
    """Acceptances of licence agreements go to a file of the test run, never to the user's."""
    starbench.set_licence_acceptance_file(tmp_path_factory.mktemp("licences") / "acceptances.json")
    yield


@pytest.fixture
def gpu_devices_under_test():
    """Every usable GPU device, opened with validation; after the test, checks that the
    validation layer reported nothing."""
    devices = [starbench.open_gpu_device(index, validation=validation_mode())
               for index in device_indices()]
    yield devices
    for device in devices:
        device.close()
        assert device.validation_messages == [], device.name
