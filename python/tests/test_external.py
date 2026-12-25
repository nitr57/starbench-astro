# SPDX-License-Identifier: GPL-3.0-or-later

"""External tools from Python: the list, finding the programs, the bridges' declarations, their
unavailability, a run with the fake tool of the C++ tests, Ctrl-C-style cancellation through the
progress callback, the time limit, and the acceptance of licence agreements."""

import os
import pathlib
import shutil
import subprocess

import numpy as np
import pytest

import starbench
from support import accept_licence, make_image

FAKE_TOOL = os.environ.get("STARBENCH_TEST_FAKE_TOOL")
BRIDGES = [d for d in starbench.processes() if d.external_tool is not None]

needs_fake_tool = pytest.mark.skipif(not FAKE_TOOL, reason="STARBENCH_TEST_FAKE_TOOL is not set")


@pytest.fixture
def no_tools(monkeypatch):
    """No program is set and no environment variable names one."""
    for tool in starbench.external_tools():
        monkeypatch.delenv(tool.environment_variable, raising=False)
        starbench.set_external_tool_path(tool.identifier, None)
    yield
    for tool in starbench.external_tools():
        starbench.set_external_tool_path(tool.identifier, None)
        starbench.withdraw_external_tool_licence(tool.identifier)


@pytest.fixture
def fake_graxpert(no_tools, monkeypatch, tmp_path):
    """GraXpert played by the fake tool, which counts its runs in tmp_path/count."""
    monkeypatch.setenv("STARBENCH_FAKE_TOOL", f"count={tmp_path / 'count'}")
    starbench.set_external_tool_path("graxpert", pathlib.Path(FAKE_TOOL))
    yield tmp_path / "count"


def runs(count_file):
    return len(count_file.read_text().splitlines()) if count_file.exists() else 0


def test_the_tools():
    tools = starbench.external_tools()
    assert [tool.identifier for tool in tools] == ["graxpert", "starnet", "siril", "rc_astro",
                                                   "deepsnr", "skyshot", "python"]
    for tool in tools:
        assert "not part of Starbench" in tool.origin
        assert tool.website.startswith("https://")
        assert tool.environment_variable == "STARBENCH_" + tool.identifier.upper()
        assert isinstance(tool.program_names, tuple) and tool.program_names
        assert repr(tool) == f"<starbench.ExternalTool {tool.identifier}>"
    with pytest.raises(KeyError):
        starbench.external_tool_status("nothing")
    with pytest.raises(KeyError):
        starbench.set_external_tool_path("nothing", "x")


def test_bridges_are_declared_as_such():
    assert {d.identifier for d in BRIDGES} >= {"graxpert_background_extraction",
                                              "starnet_star_removal", "siril_denoise",
                                              "rc_astro_noise_reduction",
                                              "deepsnr_noise_reduction"}
    for declaration in BRIDGES:
        assert declaration.repeatable is False
        assert declaration.external_tool in {t.identifier for t in starbench.external_tools()}
        assert "not part of Starbench" in declaration.description
    assert starbench.process("midtone_stretch").external_tool is None
    assert starbench.process("midtone_stretch").repeatable is True


def test_a_missing_tool_is_reported_before_anything_runs(no_tools):
    assert starbench.external_tool_discovery() is False
    status = starbench.external_tool_status("graxpert")
    assert status.found is False and status.program is None and status.source == "none"
    assert "GraXpert was not found" in status.problem
    assert 'starbench.set_external_tool_path("graxpert", <program>)' in status.problem
    reason = starbench.unavailable_reason("graxpert_denoising")
    assert reason == status.problem
    assert starbench.unavailable_reason("midtone_stretch") is None
    with pytest.raises(KeyError):
        starbench.unavailable_reason("no_such_process")
    image = starbench.Image(make_image())
    before = image.samples.copy()
    with pytest.raises(starbench.ProcessError, match="GraXpert was not found"):
        starbench.graxpert_denoising(image)
    np.testing.assert_array_equal(image.samples, before)

    starbench.set_external_tool_path("graxpert", "/no/such/program")
    # The path is given back as it was set; Windows writes the same path with other separators.
    assert pathlib.Path(starbench.external_tool_path("graxpert")) == pathlib.Path(
        "/no/such/program")
    status = starbench.external_tool_status("graxpert")
    assert status.found is False and status.source == "setting"
    assert "is not an executable file" in status.problem


@needs_fake_tool
def test_a_bridge_runs_the_tool_and_takes_its_result(fake_graxpert):
    status = starbench.probe_external_tool("graxpert")
    assert status.found and status.source == "setting"
    assert status.version == "9.9.9"
    assert starbench.external_tool_status("graxpert").version == "9.9.9"
    samples = make_image(height=40, width=50)
    image = starbench.Image(samples)
    image.keywords = [("OBJECT", "test")]
    fractions = []
    starbench.graxpert_background_extraction(image, correction="division",
                                             progress=fractions.append)
    np.testing.assert_array_equal(image.samples, np.float32(0.5) * samples + np.float32(0.25))
    assert [(k.name, k.value) for k in image.keywords] == [("OBJECT", "test")]
    assert fractions[0] == 0.0 and fractions[-1] == 1.0
    assert runs(fake_graxpert) == 1


@needs_fake_tool
def test_deepsnr_with_its_model_and_linear_stretch(no_tools, monkeypatch, tmp_path):
    arguments = tmp_path / "args"
    monkeypatch.setenv("STARBENCH_FAKE_TOOL", f"progress,args={arguments}")
    starbench.set_external_tool_path("deepsnr", pathlib.Path(FAKE_TOOL))
    accept_licence("deepsnr")
    declaration = starbench.process("deepsnr_noise_reduction")
    assert declaration.external_tool == "deepsnr"
    samples = make_image(height=512, width=520)
    image = starbench.Image(samples)
    fractions = []
    starbench.deepsnr_noise_reduction(image, model="v1", linear=True, progress=fractions.append)
    np.testing.assert_array_equal(image.samples, np.float32(0.5) * samples + np.float32(0.25))
    lines = arguments.read_text().splitlines()
    assert lines[4:] == ["--model", "1", "--stride", "480", "--linear", "--shadows-clipping",
                         "-2.8", "--target-background", "0.25", "--quiet", "--machine-progress"]
    assert fractions[0] == 0.0 and fractions[-1] == 1.0 and fractions == sorted(fractions)
    # What DeepSNR does not take is refused before it runs.
    with pytest.raises(starbench.ProcessError, match="at least 512 x 512 pixels"):
        starbench.deepsnr_noise_reduction(starbench.Image(make_image()))
    with pytest.raises(starbench.ProcessError, match="model 1 takes colour images only"):
        starbench.deepsnr_noise_reduction(starbench.Image(make_image(1, 512, 512)), model="v1")


@needs_fake_tool
def test_a_bridge_says_what_it_limited_to_0_to_1(no_tools, monkeypatch):
    monkeypatch.delenv("STARBENCH_FAKE_TOOL", raising=False)
    starbench.set_external_tool_path("rc_astro", pathlib.Path(FAKE_TOOL))
    samples = make_image(height=40, width=50)
    starbench.rc_astro_noise_reduction(starbench.Image(samples.copy()))
    samples[0, 1, 2] = 45.6
    samples[1, 3, 4] = np.nan
    image = starbench.Image(samples)
    with pytest.warns(UserWarning) as caught:
        starbench.rc_astro_noise_reduction(image)
    assert len(caught) == 1
    text = str(caught[0].message)
    assert ": RC-Astro takes samples from 0 to 1 only, so Starbench limited the image to that " \
           "range before the tool saw it: 1 sample above 1 (the highest 45.6) became 1 and 1 " \
           "without a value became 0. The tool worked on the limited image, so what lay above 1 " \
           "is lost to its result." in text
    assert "v / 46 before and v * 46 after" in text
    assert image.samples[0, 1, 2] == np.float32(0.75)


@needs_fake_tool
def test_an_exception_from_the_callback_stops_the_tool(fake_graxpert, monkeypatch):
    # GraXpert prints no progress; the bridge reports what it has while the tool runs, so that
    # the callback (and Ctrl-C) can stop a long run at any time.
    monkeypatch.setenv("STARBENCH_FAKE_TOOL", f"sleep=30000,count={fake_graxpert}")
    image = starbench.Image(make_image())
    before = image.samples.copy()
    seen = []

    def stop_soon(fraction):
        seen.append(fraction)
        if len(seen) >= 3:
            raise KeyboardInterrupt

    with pytest.raises(KeyboardInterrupt):
        starbench.graxpert_denoising(image, progress=stop_soon)
    np.testing.assert_array_equal(image.samples, before)
    assert runs(fake_graxpert) == 1


@needs_fake_tool
def test_the_time_limit(fake_graxpert, monkeypatch):
    monkeypatch.setenv("STARBENCH_FAKE_TOOL", "sleep=30000")
    assert starbench.external_time_limit() == 3600.0
    with pytest.raises(ValueError):
        starbench.set_external_time_limit(-1)
    starbench.set_external_time_limit(1)
    try:
        with pytest.raises(starbench.ProcessError, match="within the time limit of 1 second"):
            starbench.graxpert_denoising(starbench.Image(make_image()))
    finally:
        starbench.set_external_time_limit(3600)


# --- Licence agreements -------------------------------------------------------------------------

# An invented agreement; no tool's real terms are part of the tests.
INVENTED_TERMS = "INVENTED TEST AGREEMENT\r\nThese words stand in for the terms of a tool.\r\n"


def installed_copy(folder, name):
    """A copy of the fake tool in a folder of its own, as an installation of a tool."""
    folder.mkdir(parents=True, exist_ok=True)
    program = folder / (name + (".exe" if os.name == "nt" else ""))
    shutil.copyfile(FAKE_TOOL, program)
    program.chmod(0o700)
    return program


def test_which_tools_need_acceptance(no_tools):
    needing = [t.identifier for t in starbench.external_tools()
               if starbench.external_tool_licence(t.identifier).state != "not_needed"]
    assert needing == ["starnet", "deepsnr"]
    assert starbench.external_tool_licence("starnet").state == "no_program"
    with pytest.raises(ValueError, match="needs no acceptance"):
        starbench.accept_external_tool_licence("graxpert")
    with pytest.raises(KeyError):
        starbench.external_tool_licence("nothing")
    with pytest.raises(KeyError):
        starbench.accept_external_tool_licence("nothing")
    assert starbench.licence_acceptance_file().endswith("acceptances.json")


@needs_fake_tool
def test_a_tool_runs_only_after_its_agreement_is_accepted(no_tools, monkeypatch, tmp_path):
    count = tmp_path / "count"
    monkeypatch.setenv("STARBENCH_FAKE_TOOL", f"count={count}")
    folder = tmp_path / "StarNet2"
    starbench.set_external_tool_path("starnet", installed_copy(folder, "starnet2"))
    (folder / "LICENSE.txt").write_bytes(INVENTED_TERMS.encode())

    agreement = starbench.external_tool_agreement("starnet")
    assert pathlib.Path(agreement.file) == folder / "LICENSE.txt"
    assert agreement.text == INVENTED_TERMS.replace("\r\n", "\n")
    assert agreement.fingerprint.startswith("sha256:")
    assert pathlib.Path(agreement.searched[-1]) == folder
    licence = starbench.external_tool_licence("starnet")
    assert licence.state == "not_accepted" and licence.accepted_on is None
    assert 'starbench.accept_external_tool_licence("starnet")' in licence.problem
    assert starbench.unavailable_reason("starnet_star_removal") == licence.problem

    image = starbench.Image(make_image(height=512, width=512))
    before = image.samples.copy()
    with pytest.raises(starbench.ProcessError, match="it has not been accepted"):
        starbench.starnet_star_removal(image)
    np.testing.assert_array_equal(image.samples, before)
    assert not count.exists()

    # Only the agreement that was shown is accepted.
    with pytest.raises(RuntimeError, match="read it again"):
        starbench.accept_external_tool_licence("starnet", fingerprint="sha256:0")
    starbench.accept_external_tool_licence("starnet", fingerprint=agreement.fingerprint)
    licence = starbench.external_tool_licence("starnet")
    assert licence.state == "accepted" and licence.problem == ""
    assert len(licence.accepted_on) == 10 and licence.accepted_fingerprint == agreement.fingerprint
    assert '"tool": "starnet"' in pathlib.Path(starbench.licence_acceptance_file()).read_text()
    starbench.starnet_star_removal(image)
    assert len(count.read_text().splitlines()) == 1

    # Revised terms ask again; withdrawing makes the tool unusable again.
    (folder / "LICENSE.txt").write_text("INVENTED TEST AGREEMENT, revised\n")
    licence = starbench.external_tool_licence("starnet")
    assert licence.state == "terms_changed"
    assert "has changed since you accepted it" in licence.problem
    # A call without the fingerprint of the terms that were shown does not accept other terms.
    with pytest.raises(RuntimeError, match="is not the one accepted on .* pass its fingerprint"):
        starbench.accept_external_tool_licence("starnet")
    assert starbench.external_tool_licence("starnet").state == "terms_changed"
    accept_licence("starnet")
    assert starbench.external_tool_licence("starnet").state == "accepted"
    starbench.withdraw_external_tool_licence("starnet")
    assert starbench.external_tool_licence("starnet").state == "not_accepted"
    with pytest.raises(starbench.ProcessError, match="it has not been accepted"):
        starbench.starnet_star_removal(image)


@needs_fake_tool
def test_without_an_agreement_the_tool_is_blocked(no_tools, tmp_path):
    starbench.set_external_tool_path("deepsnr", installed_copy(tmp_path / "portable", "deepsnr"))
    agreement = starbench.external_tool_agreement("deepsnr")
    assert agreement.file is None and agreement.text == ""
    assert not agreement.fingerprint
    with pytest.raises(RuntimeError):
        starbench.accept_external_tool_licence("deepsnr")
    assert starbench.external_tool_licence("deepsnr").state == "not_accepted"


@needs_fake_tool
def test_shared_agreement_needs_a_choice_and_cli_and_python_share_it(no_tools, tmp_path):
    cli = os.environ.get("STARBENCH_TEST_CLI")
    if not cli:
        pytest.skip("STARBENCH_TEST_CLI is not set")
    program = installed_copy(tmp_path / "bin", "deepsnr")
    starbench.set_external_tool_path("deepsnr", program)
    unrelated = tmp_path / "LICENSE"
    unrelated.write_text("Other terms")
    suggested = starbench.external_tool_agreement("deepsnr")
    assert pathlib.Path(suggested.suggestion).samefile(unrelated)
    assert not suggested.fingerprint and not suggested.text and suggested.file is None
    with pytest.raises(RuntimeError, match="Cannot tell"):
        starbench.accept_external_tool_licence("deepsnr")
    command = [cli, "tools", "accept", "deepsnr", "--external-tool", f"deepsnr={program}",
               "--licence-file", starbench.licence_acceptance_file(), "--i-accept-the-licence"]
    blocked = subprocess.run(command, capture_output=True, text=True, timeout=60)
    assert blocked.returncode != 0 and "--agreement" in blocked.stderr

    installed = tmp_path / "share" / "licenses" / "deepsnr" / "LICENSE"
    installed.parent.mkdir(parents=True)
    installed.write_text("Automatic terms")
    chosen = tmp_path / "original.txt"
    chosen.write_text("Chosen terms")
    agreement = starbench.external_tool_agreement("deepsnr", agreement_file=chosen)
    assert agreement.text == "Chosen terms" and agreement.fingerprint.startswith("manual:")
    starbench.accept_external_tool_licence("deepsnr", fingerprint=agreement.fingerprint,
                                           agreement_file=chosen)
    # A fresh process must read the corrected path even with an automatic match.
    again = subprocess.run(command, capture_output=True, text=True, timeout=60, check=True)
    assert "was accepted on" in again.stdout
    revised = tmp_path / "revised.txt"
    revised.write_text("Revised terms")
    result = subprocess.run([*command, "--agreement", str(revised)], capture_output=True,
                            text=True, timeout=60, check=True)
    assert "Revised terms" in result.stdout
    licence = starbench.external_tool_licence("deepsnr")
    assert licence.state == "accepted" and licence.agreement.text == "Revised terms"
    revised.write_text("Changed again")
    assert starbench.external_tool_licence("deepsnr").state == "terms_changed"


@needs_fake_tool
def test_a_file_of_its_own(no_tools, tmp_path):
    before = starbench.licence_acceptance_file()
    starbench.set_licence_acceptance_file(tmp_path / "own.json")
    try:
        starbench.set_external_tool_path("deepsnr", pathlib.Path(FAKE_TOOL))
        assert starbench.external_tool_licence("deepsnr").state == "not_accepted"
        accept_licence("deepsnr")
        assert (tmp_path / "own.json").exists()
    finally:
        starbench.withdraw_external_tool_licence("deepsnr")
        starbench.set_licence_acceptance_file(before)


@needs_fake_tool
@pytest.mark.skipif(os.name == "nt", reason="the terminal of the test needs a POSIX pty")
def test_the_command_line_takes_the_word_typed_in_a_terminal(tmp_path):
    """The interactive acceptance of 'starbench-cli tools accept', which reads the word from a
    terminal only: the pseudo-terminal of the test stands for the user's."""
    import pty  # POSIX only

    cli = os.environ.get("STARBENCH_TEST_CLI")
    if not cli:
        pytest.skip("STARBENCH_TEST_CLI is not set (run the tests through ctest)")
    folder = tmp_path / "StarNet2"
    program = installed_copy(folder, "starnet2")
    (folder / "LICENSE.txt").write_text(INVENTED_TERMS)
    file = tmp_path / "acceptances.json"

    def accept(word):
        leader, follower = pty.openpty()
        try:
            run = subprocess.Popen([cli, "tools", "accept", "starnet", "--external-tool",
                                    f"starnet={program}", "--licence-file", str(file)],
                                   stdin=follower, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True)
            os.write(leader, (word + "\n").encode())
            output, _ = run.communicate(timeout=60)
            return run.returncode, output
        finally:
            os.close(leader)
            os.close(follower)

    code, output = accept("no")
    assert code == 1
    assert "INVENTED TEST AGREEMENT" in output and "Type accept to accept it" in output
    assert "Declined: StarNet2 does not run from Starbench." in output
    assert not file.exists()
    code, output = accept("accept")
    assert code == 0, output
    assert "Accepted the licence agreement of StarNet2 on " in output
    assert '"tool": "starnet"' in file.read_text()
