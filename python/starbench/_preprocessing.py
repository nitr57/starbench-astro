# SPDX-License-Identifier: GPL-3.0-or-later

"""starbench.preprocess: the run of an arrangement of preprocessing, with the star catalogue of
starbench.solve for its plate solving."""

from . import _engine
from ._catalogue import _folder, _local, urllib_transport


def preprocess(arrangement, *, device=None, threads=0, progress=None, local=None, cache=None,
               online=True, transport=None):
    """Runs an arrangement (a starbench.Arrangement or the path of its file) as the program's
    Preprocessing does: masters, calibration with cosmetic correction, debayering of a colour
    camera's lights, registration per target, the rules of Frame Review, local normalisation, the
    integration of each stack, drizzle integration, colour images and plate solving, as far as
    they are on, into its output folder (masters/, stacks/, registered/<target>/registration.json,
    logs/ with report.txt, report.json, run.log, the arrangement as run and the record of the run,
    journal.json). device (a GpuDevice, or None for the CPU) runs the masters, the resampling
    of the registration and the integrations there, with the same results; threads limits the
    threads (0 for one per core); progress receives the share of the whole run done.

    Plate Solve solves against the star catalogue as solve does: the local catalogue (local, by
    default the downloaded one), the cache (cache, by default the standard one) and, with online,
    the Gaia archive and VizieR through transport (urllib_transport by default).

    With existing 'skip' a step whose frames and settings are unchanged since an earlier run into
    the folder is taken from it (the frames by path, size and time of change, or by content with
    Arrangement.compare_content): Arrangement.resume(folder) gives the arrangement of the last
    run to run again, so that a run that was cancelled, failed or stopped goes on. One run at a
    time writes into an output folder: another raises ProcessError while it runs.

    Frame Review's 'review' (Review before integrating) stops a run of the program's
    Preprocessing window for a review of the lights of each stack; this run never stops: it
    integrates the lights the rules keep, and goes on with a run that waits for that review (with
    Arrangement.resume). Arrangement.leave_out leaves lights out by hand, as that review does.

    Returns the report as a dict: what Arrangement.check() returns, each step with its 'state'
    ('done', 'done_with_failures', 'failed', 'not_run', 'cancelled' or 'waiting'), 'summary',
    'reason', 'warnings', 'failures', 'details', 'results' (the files it made that can be
    opened), 'reference', 'left_out', 'taken', 'earlier' (for a step taken from an earlier run,
    when that run made it), 'frames_done', 'frames_failed' and 'seconds'; besides 'cancelled',
    'seconds' (the time of this run alone, without that of earlier runs whose steps it took),
    'waiting' (empty: only the window's run waits for a review) and 'log' (the lines of run.log).

    Raises ProcessError, with the findings, where a problem keeps the run from starting (nothing
    is written then). Releases the GIL; Ctrl-C or an exception of progress or of the transport
    cancels the run: the results of the steps done stay, those of the step it stopped in and the
    intermediate files are removed, the logs are written, and the exception is raised.
    """
    if online and transport is None:
        transport = urllib_transport
    return _engine._preprocess(arrangement, device=device, threads=threads, progress=progress,
                               local=_local(local), cache=_folder(cache),
                               transport=transport if online else None)
