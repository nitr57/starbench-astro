# SPDX-License-Identifier: GPL-3.0-or-later
"""Keep each Actions package within the lifetime of the exact source upload it checked."""

import argparse
from datetime import datetime, timedelta, timezone
from http.client import HTTPException, HTTPSConnection
import json
import os
from pathlib import Path
import re
from time import sleep

from compliance import require


# Twice the package upload step's time limit, including time between the two steps.
RESERVE = timedelta(hours=1)
# GitHub can answer 404 for a moment after an upload: the seconds before each further request.
WAITS = (2, 4, 8, 16, 30)


def metadata(artifact_id):
    require(re.fullmatch(r"[1-9][0-9]*", artifact_id), "Missing or invalid artifact ID")
    for wait in (*WAITS, None):
        status, info = request(artifact_id)
        if status != 404 or wait is None:
            break
        print(f"Artifact {artifact_id} is not listed yet, asking again in {wait} s", flush=True)
        sleep(wait)
    require(status == 200, f"Artifact {artifact_id} unavailable (HTTP {status})")
    return info


def request(artifact_id):
    repo = os.environ["GITHUB_REPOSITORY"]
    connection = HTTPSConnection("api.github.com", timeout=30)
    try:
        connection.request("GET", f"/repos/{repo}/actions/artifacts/{artifact_id}", headers={
            "User-Agent": "Starbench-package-check",
            "Accept": "application/vnd.github+json",
            "Authorization": "Bearer " + os.environ["GITHUB_TOKEN"],
        })
        result = connection.getresponse()
        return result.status, json.load(result) if result.status == 200 else None
    finally:
        connection.close()


def expiry(artifact_id, name, run):
    info = metadata(artifact_id)
    require(isinstance(info, dict) and str(info.get("id")) == artifact_id and
            info.get("name") == name and isinstance(info.get("workflow_run"), dict) and
            str(info["workflow_run"].get("id")) == run,
            f"Expected {name} ({artifact_id}) from run {run}")
    stamp = info.get("expires_at")
    require(info.get("expired") is False and isinstance(stamp, str),
            f"Expired or missing expiry for {name}")
    end = datetime.fromisoformat(stamp.replace("Z", "+00:00"))
    require(end.tzinfo is not None, f"Missing time zone for {name}")
    print(f"{name} ({artifact_id}) expires at {stamp}")
    return end


def package_days(requested, source_end, now):
    days = min(requested, (source_end - now - RESERVE).days)
    require(days > 0, "Too little source lifetime for a package upload")
    return days


def check_upload(source_end, package_end, now):
    require(now < package_end < source_end,
            "Check the uploaded package immediately: its sources must remain available longer")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source_id")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--before", type=int, metavar="DAYS")
    mode.add_argument("--after", nargs=2, metavar=("PACKAGE_ID", "FILE"))
    args = parser.parse_args()
    run = os.environ["GITHUB_RUN_ID"]
    source_end = expiry(args.source_id, "starbench-sources", run)
    if args.before is not None:
        days = package_days(args.before, source_end, datetime.now(timezone.utc))
        print(f"Keeping the package for {days} days")
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
            print(f"days={days}", file=output)
    else:
        package_id, path = args.after
        package_end = expiry(package_id, Path(path).name, run)
        check_upload(source_end, package_end, datetime.now(timezone.utc))


if __name__ == "__main__":
    try:
        main()
    except (HTTPException, KeyError, OSError, ValueError) as error:
        raise SystemExit(f"Cannot verify artifact lifetimes: {error}. "
                         "Review any uploads and rerun the full workflow including sources.")
