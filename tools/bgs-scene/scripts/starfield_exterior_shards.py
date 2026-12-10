# -*- coding: utf-8 -*-
"""Run `starfield_exterior_build.py --shard i/N` for i in 0..N-1 in parallel, then merge.

A shard whose log stops growing for --stall-seconds is treated as hung: only the process tree this
run started is killed, the stall is written to work/stall.json with the shard index, pid and its
last log lines, and the exit code is 3. Same for a whole-run timeout, so an unattended build never
hangs silently.

  python starfield_exterior_shards.py 6 -- --refs refs.json --bases bases.json --data <Data> --all --all-extent
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
BUILD = HERE / "starfield_exterior_build.py"
CREATE_NO_WINDOW = 0x08000000


def work_dir(extra: list[str]) -> Path:
    """Where the build writes, so the launcher's logs sit beside it."""
    for i, token in enumerate(extra):
        if token == "--work" and i + 1 < len(extra):
            return Path(extra[i + 1]).resolve()
        if token.startswith("--work="):
            return Path(token.split("=", 1)[1]).resolve()
    return Path(os.environ.get("BGS_EXTERIOR_WORK", "exterior-work")).resolve()


PATH_OPTIONS = ("--refs", "--bases", "--data", "--cli", "--archive", "--work")


def absolutise(extra: list[str]) -> list[str]:
    """Resolve the build's path options against this launcher's cwd.

    Shards run with the work directory as their cwd, so a relative --refs/--bases would
    resolve against the wrong place; the launcher owns the translation."""
    out: list[str] = []
    index = 0
    while index < len(extra):
        token = extra[index]
        if token in PATH_OPTIONS and index + 1 < len(extra):
            out.append(token)
            out.append(str(Path(extra[index + 1]).resolve()))
            index += 2
            continue
        matched = next((option for option in PATH_OPTIONS if token.startswith(option + "=")), None)
        if matched:
            out.append(matched + "=" + str(Path(token.split("=", 1)[1]).resolve()))
            index += 1
            continue
        out.append(token)
        index += 1
    return out


def tail(path: Path, lines: int = 8) -> list[str]:
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    return text.splitlines()[-lines:]


def kill_tree(proc: subprocess.Popen) -> None:
    """Kill only the process tree this run started."""
    if proc.poll() is not None:
        return
    subprocess.run(["taskkill", "/PID", str(proc.pid), "/T", "/F"],
                   capture_output=True, creationflags=CREATE_NO_WINDOW)


def main() -> int:
    # Everything before a literal `--` configures this launcher; everything after goes to the build.
    argv = sys.argv[1:]
    split = argv.index("--") if "--" in argv else len(argv)
    own, extra = argv[:split], absolutise(argv[split + 1:])
    ap = argparse.ArgumentParser()
    ap.add_argument("count", type=int, nargs="?", default=6)
    ap.add_argument("--stall-seconds", type=int, default=1800)
    ap.add_argument("--max-seconds", type=int, default=7200)
    ap.add_argument("--report-every", type=int, default=60)
    a = ap.parse_args(own)
    count = a.count
    work = work_dir(extra)
    LOGS = work / "logs"
    LOGS.mkdir(parents=True, exist_ok=True)
    for stale in LOGS.glob("shard*.log"):
        stale.unlink()
    t0 = time.time()
    procs: list[subprocess.Popen] = []
    logs: list[Path] = []
    handles = []
    for i in range(count):
        log = LOGS / ("shard%d.log" % i)
        fh = log.open("wb")
        handles.append(fh)
        cmd = [sys.executable, "-X", "utf8", "-I", "-B", str(BUILD),
               "--shard", "%d/%d" % (i, count)] + extra
        procs.append(subprocess.Popen(cmd, cwd=str(work), stdout=fh, stderr=subprocess.STDOUT,
                                      creationflags=CREATE_NO_WINDOW))
        logs.append(log)
    print("started %d shards (pids %s) work=%s args=%s" %
          (count, ",".join(str(p.pid) for p in procs), work, " ".join(extra)), flush=True)

    def shutdown(reason: str, detail: dict) -> int:
        for p in procs:
            kill_tree(p)
        for fh in handles:
            try:
                fh.flush()
                fh.close()
            except OSError:
                pass
        detail["reason"] = reason
        detail["elapsedSeconds"] = round(time.time() - t0, 1)
        detail["shardLogs"] = {str(p.name): tail(p, 12) for p in logs}
        (work / "stall.json").write_text(json.dumps(detail, indent=1), encoding="utf-8")
        print("STOPPED (%s): %s" % (reason, json.dumps(detail.get("stalledShard", ""))), flush=True)
        return 3

    last_report = 0.0
    while True:
        alive = [i for i, p in enumerate(procs) if p.poll() is None]
        if not alive:
            break
        now = time.time()
        for i in alive:
            log = logs[i]
            mtime = log.stat().st_mtime if log.exists() else t0
            if now - mtime > a.stall_seconds:
                return shutdown("shard_stalled", {
                    "stalledShard": i,
                    "silentSeconds": round(now - mtime, 1),
                    "pid": procs[i].pid,
                    "lastLines": tail(log, 12),
                    "otherShardAlive": [j for j in alive if j != i],
                })
        if now - t0 > a.max_seconds:
            return shutdown("run_timeout", {"alive": alive, "limitSeconds": a.max_seconds})
        if now - last_report >= a.report_every:
            last_report = now
            parts = []
            for i in range(count):
                line = (tail(logs[i], 1) or ["(no output yet)"])[-1].strip()
                parts.append("%d:%s" % (i, line[:110]))
            print("  t=%.0fs alive=%d | %s" % (now - t0, len(alive), " | ".join(parts)), flush=True)
        time.sleep(5)

    for fh in handles:
        try:
            fh.flush()
            fh.close()
        except OSError:
            pass
    codes = [p.returncode for p in procs]
    print("shards finished: codes=%s in %.0fs" % (codes, time.time() - t0), flush=True)
    if any(c != 0 for c in codes):
        (work / "stall.json").write_text(json.dumps(
            {"reason": "shard_failed", "codes": codes,
             "shardLogs": {str(p.name): tail(p, 15) for p in logs}}, indent=1), encoding="utf-8")
        return 4
    merge = subprocess.run([sys.executable, "-X", "utf8", "-I", "-B", str(BUILD),
                            "--merge", str(count)] + extra, cwd=str(work),
                           creationflags=CREATE_NO_WINDOW)
    (work / "run_summary.json").write_text(json.dumps(
        {"shards": count, "args": extra, "codes": codes,
         "wallSeconds": round(time.time() - t0, 1), "mergeExit": merge.returncode}, indent=1),
        encoding="utf-8")
    print("merge exit %d, wall %.0fs" % (merge.returncode, time.time() - t0), flush=True)
    return 0 if merge.returncode == 0 else 5


if __name__ == "__main__":
    sys.exit(main())
