# SPDX-License-Identifier: GPL-3.0-or-later

"""Preprocessing from raw frames to stacks: starbench.Arrangement, its check and
starbench.preprocess, on the synthetic frames of one night (make_preprocessing_frames: bias,
darks, flats and lights of the filters L and R of the target M 31); with lights that say where
they point and a local catalogue of their stars, the plate solving of the stacks offline and the
run resumed from its output folder; Review before integrating, which Python does not stop for,
the time of a run, and lights left out by hand and taken back."""

import json
import os
import subprocess

import pytest

import starbench

MAKE_FRAMES = os.environ.get("STARBENCH_TEST_MAKE_PREPROCESSING_FRAMES")
pytestmark = pytest.mark.skipif(not MAKE_FRAMES,
                                reason="STARBENCH_TEST_MAKE_PREPROCESSING_FRAMES is not set")

STACK_L = "m31|L|60"


@pytest.fixture(scope="module")
def night(tmp_path_factory):
    folder = tmp_path_factory.mktemp("night") / "frames"
    subprocess.run([MAKE_FRAMES, str(folder)], check=True)
    return folder


def arrangement_of(night, output):
    arrangement = starbench.Arrangement()
    assert arrangement.add(night) == 20
    arrangement.output_folder = output
    return arrangement


def key_of(plan, kind, title_end):
    """The key of the scope of the first step of the kind whose title ends so."""
    for step in plan["steps"]:
        if step["kind"] == kind and step["title"].endswith(title_end):
            return step.get("group") or step.get("target") or step.get("stack")
    raise AssertionError(f"no {kind} step ending in {title_end!r}")


def test_a_new_arrangement():
    arrangement = starbench.Arrangement()
    assert arrangement.preset == "balanced"
    assert arrangement.frames == []
    assert arrangement.output_folder == ""
    assert arrangement.existing == "fail"
    assert arrangement.intermediate == "remove"
    assert arrangement.memory is None
    assert arrangement.format is None
    assert arrangement.compare_content is False
    assert arrangement.is_on("integration")
    assert "no output folder" in repr(arrangement)


def test_the_check_finds_the_missing_output_folder(night):
    arrangement = starbench.Arrangement()
    arrangement.add(night)
    plan = arrangement.check()
    assert not plan["runnable"]
    problems = [f["text"] for f in plan["findings"] if f["severity"] == "problem"]
    assert problems == ["Choose an output folder."]


def test_the_plan_names_its_steps_and_scopes(night, tmp_path):
    plan = arrangement_of(night, tmp_path / "out").check()
    assert plan["runnable"]
    kinds = [step["kind"] for step in plan["steps"]]
    assert kinds.count("master") == 4
    assert kinds.count("calibration") == 2
    assert kinds.count("integration") == 2
    assert all(step["state"] == "waiting" for step in plan["steps"])
    assert key_of(plan, "integration", " L") == STACK_L
    assert key_of(plan, "calibration", "2026-11-13").startswith("light|")
    assert plan["output_folder"] == str(tmp_path / "out")


def test_frames_with_their_kind_and_wrong_paths(night, tmp_path):
    arrangement = starbench.Arrangement()
    assert arrangement.add([night / "lights"], kind="light") == 8
    assert {frame["kind"] for frame in arrangement.frames} == {"light"}
    # Added again: no frame twice.
    assert arrangement.add(night) == 12
    assert len(arrangement.frames) == 20
    assert arrangement.remove(night / "bias" / "bias_0.fits") == 1
    with pytest.raises(ValueError, match="there is no such file or folder"):
        arrangement.add(tmp_path / "nowhere")
    (tmp_path / "empty").mkdir()
    with pytest.raises(ValueError, match="holds no FITS, XISF, TIFF or camera raw file"):
        arrangement.add(tmp_path / "empty")
    with pytest.raises(ValueError, match="unknown kind 'lights'"):
        arrangement.add(night, kind="lights")


def test_settings_for_all_and_own_settings(night, tmp_path):
    arrangement = arrangement_of(night, tmp_path / "out")
    group = key_of(arrangement.check(), "calibration", "2026-11-13")
    arrangement.set("integration", "sigma_high", 2.5, scope=f"stack:{STACK_L}")
    arrangement.set("calibration", "output_pedestal", 100, scope=f"group:{group}")
    arrangement.set("integration", "sigma_low", 3.5)
    arrangement.switch("local_normalisation", False)
    arrangement.switch("frame_review", False, scope=f"stack:{STACK_L}")
    assert arrangement.value("integration", "sigma_high", scope=f"stack:{STACK_L}") == 2.5
    assert arrangement.value("integration", "sigma_high") == 3.0
    assert arrangement.value("integration", "sigma_low") == 3.5
    assert not arrangement.is_on("local_normalisation")

    written = json.loads(arrangement.to_json())
    processes = written["processes"]
    assert processes["integration"]["own"] == [{"stack": STACK_L,
                                                "values": {"sigma_high": "2.5"}}]
    assert processes["calibration"]["own"][0] == {"group": group,
                                                  "values": {"output_pedestal": "100"}}
    assert processes["frame_review"]["own"][0] == {"stack": STACK_L, "on": False}
    assert processes["local_normalisation"]["on"] is False

    arrangement.reset("integration", f"stack:{STACK_L}")
    assert arrangement.value("integration", "sigma_high", scope=f"stack:{STACK_L}") == 3.0

    with pytest.raises(ValueError, match="unknown process 'stretch'"):
        arrangement.set("stretch", "amount", 1)
    with pytest.raises(ValueError, match="the scope 'stack:m31' is none of masters"):
        arrangement.set("masters", "sigma_low", 3, scope="stack:m31")
    with pytest.raises(starbench.ParameterError):
        arrangement.set("integration", "sigma_high", "fast")
    with pytest.raises(starbench.ParameterError):
        arrangement.set("integration", "no_such_parameter", 1)
    with pytest.raises(ValueError, match="unknown preset"):
        arrangement.preset = "slow"
    with pytest.raises(ValueError, match="unknown value 'keep' of intermediate"):
        arrangement.intermediate = "keep"


def test_the_preset_and_the_run_settings(night, tmp_path):
    arrangement = arrangement_of(night, tmp_path / "out")
    arrangement.set("integration", "sigma_high", 2.5, scope=f"stack:{STACK_L}")
    arrangement.preset = "quick"
    assert arrangement.preset == "quick"
    # Own settings stay.
    assert arrangement.value("integration", "sigma_high", scope=f"stack:{STACK_L}") == 2.5
    arrangement.existing = "replace"
    arrangement.intermediate = "keep_all"
    arrangement.memory = 512
    arrangement.format = "xisf"
    assert (arrangement.existing, arrangement.intermediate) == ("replace", "keep_all")
    assert (arrangement.memory, arrangement.format) == (512, "xisf")
    arrangement.memory = None
    arrangement.format = None
    assert (arrangement.memory, arrangement.format) == (None, None)
    # The range of the arrangement file.
    for memory in (32, 1048577):
        with pytest.raises(ValueError, match="from 64 to 1048576"):
            arrangement.memory = memory
    assert arrangement.memory is None


def test_an_arrangement_written_and_read(night, tmp_path):
    arrangement = arrangement_of(night, tmp_path / "out")
    arrangement.preset = "thorough"
    arrangement.set("integration", "sigma_high", 2.5, scope=f"stack:{STACK_L}")
    arrangement.name_target(key_of(arrangement.check(), "calibration", "2026-11-13"), "Andromeda")
    path = tmp_path / "arrangement.json"
    arrangement.write(path)
    read = starbench.Arrangement.read(path)
    assert read == arrangement
    assert starbench.Arrangement.from_json(path.read_text()) == arrangement
    assert read.preset == "thorough"


def test_arrangements_that_cannot_be_read(tmp_path):
    with pytest.raises(ValueError):
        starbench.Arrangement.read(tmp_path / "nowhere.json")
    with pytest.raises(ValueError, match="version 1"):
        starbench.Arrangement.from_json(
            '{"format": "starbench-preprocessing", "version": 1, "frames": []}')
    with pytest.warns(UserWarning):
        read = starbench.Arrangement.from_json(
            '{"format": "starbench-preprocessing", "version": 2, '
            '"run": {"existing": "sometimes"}}')
    assert read.existing == "fail"


def test_preprocess_from_frames_to_stacks(night, tmp_path):
    arrangement = arrangement_of(night, tmp_path / "out")
    shares = []
    report = starbench.preprocess(arrangement, progress=shares.append)
    assert not report["cancelled"]
    assert [step["state"] for step in report["steps"]] == ["done"] * len(report["steps"])
    assert shares[0] == 0.0 and shares[-1] == 1.0
    assert shares == sorted(shares)
    out = tmp_path / "out"
    for name in ("stacks/M_31_L.fits", "stacks/M_31_R.fits", "masters/master_bias.fits",
                 "logs/report.json", "logs/run.log", "logs/arrangement.json"):
        assert (out / name).is_file(), name
    assert report["log"]
    assert report["runnable"]
    stacks = [step for step in report["steps"] if step["kind"] == "integration"]
    assert [os.path.basename(path) for step in stacks for path in step["results"]] == [
        "M_31_L.fits", "M_31_R.fits"]
    stack = starbench.load_image(out / "stacks" / "M_31_L.fits")
    assert stack.width > 0

    # Again from the file of the arrangement as run: the results exist, so it does not start.
    with pytest.raises(starbench.ProcessError, match="exists already"):
        starbench.preprocess(out / "logs" / "arrangement.json")
    arrangement.existing = "replace"
    assert not starbench.preprocess(arrangement, threads=1)["cancelled"]


def test_preprocess_on_every_device_gives_the_cpu_stacks(night, tmp_path, gpu_devices_under_test):
    on_cpu = arrangement_of(night, tmp_path / "cpu")
    starbench.preprocess(on_cpu)
    expected = starbench.load_image(tmp_path / "cpu" / "stacks" / "M_31_L.fits").samples
    for index, device in enumerate(gpu_devices_under_test):
        arrangement = arrangement_of(night, tmp_path / f"gpu_{index}")
        report = starbench.preprocess(arrangement, device=device)
        assert all(step["state"] == "done" for step in report["steps"]), device.name
        stack = starbench.load_image(tmp_path / f"gpu_{index}" / "stacks" / "M_31_L.fits")
        assert (stack.samples == expected).all(), device.name


def test_preprocess_refuses_what_cannot_run(night, tmp_path):
    arrangement = starbench.Arrangement()
    arrangement.add(night)
    with pytest.raises(starbench.ProcessError, match="Choose an output folder"):
        starbench.preprocess(arrangement)
    with pytest.raises(TypeError):
        starbench.preprocess(42)


def test_preprocess_is_cancelled_by_an_exception_of_progress(night, tmp_path):
    arrangement = arrangement_of(night, tmp_path / "out")

    def progress(share):
        if share > 0.0:
            raise KeyboardInterrupt

    with pytest.raises(KeyboardInterrupt):
        starbench.preprocess(arrangement, progress=progress)
    assert (tmp_path / "out" / "logs" / "report.txt").is_file()


def test_the_parameters_of_a_process():
    parameters = {p.identifier: p for p in starbench.preprocessing_parameters("integration")}
    assert parameters["sigma_high"].minimum_positive == 0
    cutoff = parameters["winsorisation_cutoff"]
    assert cutoff.minimum_positive == 1
    text = " ".join(starbench._processes._parameter_text(cutoff).split())
    assert "0 or a real number from 1.0 σ to 50.0 σ" in text
    with pytest.raises(ValueError, match="unknown process"):
        starbench.preprocessing_parameters("stretch")


@pytest.mark.parametrize("value", [-1, 0.5, 51])
def test_cutoff_error_gives_the_value_and_both_limits(value):
    with pytest.raises(starbench.ParameterError) as error:
        starbench.Arrangement().set("integration", "winsorisation_cutoff", value)
    assert f"{value} is not allowed (use 0 or a real number from 1 to 50)" in str(error.value)


@pytest.fixture(scope="module")
def pointing(tmp_path_factory):
    """Lights of L that say where they point, and a local catalogue of their stars."""
    folder = tmp_path_factory.mktemp("pointing")
    subprocess.run([MAKE_FRAMES, str(folder / "frames"), "L", "--catalogue",
                    str(folder / "catalogue")], check=True)
    return folder


def test_preprocess_solves_against_the_local_catalogue_and_resumes(pointing, tmp_path):
    arrangement = starbench.Arrangement()
    arrangement.add(pointing / "frames")
    arrangement.output_folder = tmp_path / "out"
    arrangement.switch("plate_solve", True)
    arrangement.existing = "skip"

    catalogue = {"local": pointing / "catalogue", "cache": tmp_path / "cache", "online": False}
    report = starbench.preprocess(arrangement, **catalogue)
    assert not report["cancelled"] and report["runnable"]
    assert [step["state"] for step in report["steps"]] == ["done"] * len(report["steps"])
    solving = [step for step in report["steps"] if step["kind"] == "plate_solve"]
    assert len(solving) == 1
    assert solving[0]["summary"].startswith("Solved M_31_L.fits")
    solution = starbench.read_world_coordinates(
        starbench.load_image(tmp_path / "out" / "stacks" / "M_31_L.fits"))
    assert solution is not None
    assert (tmp_path / "out" / "logs" / "journal.json").is_file()

    # The run resumed from its folder: every step is taken from the earlier run.
    resumed = starbench.Arrangement.resume(tmp_path / "out")
    assert resumed.existing == "skip"
    plan = resumed.check()
    assert any(finding["form"].startswith("{1} of {2} steps are taken from an earlier run")
               for finding in plan["findings"])
    again = starbench.preprocess(resumed, **catalogue)
    assert all(step["earlier"] for step in again["steps"])

    # A stack gone: its integration and its plate solving are made again, with the steps whose
    # intermediate files it reads; the masters are taken.
    (tmp_path / "out" / "stacks" / "M_31_L.fits").unlink()
    again = starbench.preprocess(starbench.Arrangement.resume(tmp_path / "out"), **catalogue)
    made = {step["kind"] for step in again["steps"] if not step["earlier"]}
    assert {"integration", "plate_solve"} <= made
    assert "master" not in made
    assert all(step["state"] == "done" for step in again["steps"])
    assert starbench.read_world_coordinates(
        starbench.load_image(tmp_path / "out" / "stacks" / "M_31_L.fits")) is not None

    # Without the record of the run, Skip takes nothing: the results there refuse the run, which
    # changes nothing; Replace makes them again.
    (tmp_path / "out" / "logs" / "journal.json").unlink()
    forms = [finding["form"] for finding in arrangement.check()["findings"]
             if finding["severity"] == "problem"]
    assert any(form.startswith("The output folder holds {1} result(s) of the plan")
               for form in forms)
    with pytest.raises(starbench.ProcessError,
                       match="but no trusted record of the run that made them"):
        starbench.preprocess(arrangement, **catalogue)
    assert not (tmp_path / "out" / "logs" / "journal.json").exists()
    arrangement.existing = "replace"
    replaced = starbench.preprocess(arrangement, **catalogue)
    assert not any(step["earlier"] for step in replaced["steps"])
    assert all(step["state"] == "done" for step in replaced["steps"])

    with pytest.raises(ValueError, match="holds no record or arrangement of a run"):
        starbench.Arrangement.resume(pointing / "frames")


def test_review_before_integrating_does_not_stop_and_lights_are_left_out_by_hand(night,
                                                                                 tmp_path):
    arrangement = arrangement_of(night, tmp_path / "out")
    arrangement.existing = "skip"
    # The registered lights stay, so that the steps before the integration are taken.
    arrangement.intermediate = "keep_all"
    arrangement.set("frame_review", "review", True)
    assert any(finding["form"].startswith("Review before integrating is on for {1} stack(s)")
               for finding in arrangement.check()["findings"])
    # Python does not stop for the review: every step is done, no stack waits.
    report = starbench.preprocess(arrangement)
    assert [step["state"] for step in report["steps"]] == ["done"] * len(report["steps"])
    assert report["waiting"] == []
    assert report["seconds"] > 0

    # A light of L left out by hand: the stack of L is integrated again without it.
    lights = sorted(frame["path"] for frame in arrangement.frames
                    if frame["path"].endswith(".fits") and "/lights/" in frame["path"]
                    and "_L_" in os.path.basename(frame["path"]))
    assert arrangement.left_out == []
    assert arrangement.leave_out(lights[0]) == 1
    assert arrangement.leave_out([lights[0]]) == 0
    assert arrangement.left_out == [lights[0]]
    with pytest.raises(ValueError, match="is no frame of the arrangement"):
        arrangement.leave_out(tmp_path / "nowhere.fits")
    assert json.loads(arrangement.to_json())["left_out"] == [lights[0]]
    assert any(finding["form"] == "{1}: {2} light(s) are left out by hand at its review."
               for finding in arrangement.check()["findings"])
    again = starbench.preprocess(arrangement)
    integrations = {step["title"]: step for step in again["steps"]
                    if step["kind"] == "integration"}
    stack_l = next(step for title, step in integrations.items() if title.endswith(" L"))
    stack_r = next(step for title, step in integrations.items() if title.endswith(" R"))
    assert not stack_l["earlier"] and stack_l["frames_done"] == len(lights) - 1
    assert stack_r["earlier"]
    assert all(step["earlier"] for step in again["steps"]
               if step["kind"] in ("master", "calibration", "registration", "measures"))

    # Taken back: integrated with every light again.
    assert arrangement.take_back(lights) == 1
    assert arrangement.left_out == []
    back = starbench.preprocess(arrangement)
    stack_l = next(step for step in back["steps"]
                   if step["kind"] == "integration" and step["title"].endswith(" L"))
    assert stack_l["frames_done"] == len(lights)


def test_compare_content_is_kept_and_named_by_the_check(night, tmp_path):
    arrangement = arrangement_of(night, tmp_path / "out")
    arrangement.compare_content = True
    assert json.loads(arrangement.to_json())["run"]["compare_content"] is True
    report = starbench.preprocess(arrangement)
    assert [step["state"] for step in report["steps"]] == ["done"] * len(report["steps"])
    arrangement.existing = "skip"
    forms = [finding["form"] for finding in arrangement.check()["findings"]]
    assert ("{1} of {2} steps are taken from an earlier run: their settings are unchanged, and "
            "their frames by their content.") in forms
    arrangement.compare_content = False
    assert "compare_content" not in json.loads(arrangement.to_json()).get("run", {})


def test_a_relative_output_folder_is_made_absolute(tmp_path, monkeypatch):
    monkeypatch.chdir(tmp_path)
    arrangement = starbench.Arrangement()
    arrangement.output_folder = "out/./sub/../"
    assert arrangement.output_folder == (tmp_path / "out").as_posix()
