#!/usr/bin/env python3.12
"""agentshot.py -- drive vanilla Quake from scripts: load a map, place the player,
pick a weapon, take a screenshot and collect fps / renderer statistics.

Examples
  tools/agentshot.py --map e1m1 --out /tmp/e1m1
  tools/agentshot.py --map e1m1 --pos 480 -352 88 --angles 0 90 0 --weapon rocketlauncher \
      --pause --bench 120 --out /tmp/shot
  tools/agentshot.py --map start --pos 0 0 0 --cmd "r_drawviewmodel 0" --nohud --out /tmp/x
  tools/agentshot.py --demo demo1 --out /tmp/demo1      # timedemo benchmark
  tools/agentshot.py --map e1m3 --fixed --ents 0,3 --ents-filter monster_ --shot-at 3 --out /tmp/e1m3

Outputs <out>.png (native engine resolution), <out>.json (bench + state), <out>.log
(engine stdout). Prints the JSON to stdout. Exit status 0 on success.
Positions are the player origin (eye is origin + 22 z). Angles are pitch yaw roll
in degrees (pitch > 0 looks down, yaw 0 = +x, 90 = +y).
"""

import argparse
import json
import os
import re
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# build-darwin / build-linux, as written by Quake/WinQuake/Makefile.sdl
ENGINE = os.path.join(ROOT, "Quake", "WinQuake", "build-" + os.uname().sysname.lower(), "quake")
# cfg scratch files id1/agent_*.cfg. They live in the gamedir root, not a subdirectory:
# with the shareware pak0 (no pak1) COM_FindFile refuses paths containing "/" (vanilla).
AGENT_DIR = os.path.join(ROOT, "id1")

WEAPONS = {  # name -> (give item, impulse)
    "axe": (None, 1),
    "shotgun": ("2", 2),
    "supershotgun": ("3", 3),
    "nailgun": ("4", 4),
    "supernailgun": ("5", 5),
    "grenadelauncher": ("6", 6),
    "rocketlauncher": ("7", 7),
    "lightning": ("8", 8),
}
WEAPON_ALIASES = {"ssg": "supershotgun", "sg": "shotgun", "ng": "nailgun", "sng": "supernailgun",
                  "gl": "grenadelauncher", "rl": "rocketlauncher", "lg": "lightning",
                  "thunderbolt": "lightning"}


def parse_args():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--map", help="map to load, e.g. e1m1, start, dm3")
    p.add_argument("--demo", help="run a timedemo instead (e.g. demo1) and report fps")
    p.add_argument("--pos", nargs=3, type=float, metavar=("X", "Y", "Z"), help="player origin")
    p.add_argument("--angles", nargs=3, type=float, metavar=("PITCH", "YAW", "ROLL"), help="view angles")
    p.add_argument("--weapon", help="axe shotgun supershotgun nailgun supernailgun grenadelauncher "
                                    "rocketlauncher lightning (or 1-8, sg/ssg/ng/sng/gl/rl/lg)")
    p.add_argument("--skill", type=int, default=1, help="0-3 (default 1)")
    p.add_argument("--renderer", choices=("soft", "gl"), default="soft",
                   help="soft: the software renderer (quake); gl: GLQuake (glquake, needs a GL display: "
                        "xvfb-run when headless)")
    p.add_argument("--game", help="a mission pack's or mod's folder beside id1 (-game), e.g. hipnotic")
    p.add_argument("--no-god", action="store_true", help="don't enable god mode")
    p.add_argument("--no-notarget", action="store_true", help="don't enable notarget")
    p.add_argument("--pause", action="store_true", help="freeze the world before measuring/capturing")
    p.add_argument("--nohud", action="store_true", help="hide the status bar (viewsize 120)")
    p.add_argument("--fov", type=float, help="field of view (default 90)")
    p.add_argument("--settle", type=int, default=30, help="frames to wait after setup (default 30)")
    p.add_argument("--bench", type=int, default=60, help="frames to measure (default 60)")
    p.add_argument("--width", type=int, default=640)
    p.add_argument("--height", type=int)
    p.add_argument("--cmd", action="append", default=[], help="extra console command (repeatable), run after setup")
    p.add_argument("--show", action="store_true", help="show the window (default: hidden)")
    p.add_argument("--sound", action="store_true", help="enable sound/music (default: off)")
    p.add_argument("--timeout", type=float, default=90)
    p.add_argument("--ents", help="server times T[,T...] (sv.time, seconds): write <out>.ents.<T>.json "
                                  "with agent_ents at each; the map starts at sv.time 1.2")
    p.add_argument("--ents-filter", default="", help="classname prefix for --ents, e.g. monster_ (default: all)")
    p.add_argument("--shot-at", metavar="T", help="take the screenshot at server time T instead of after --settle")
    p.add_argument("--fixed", action="store_true",
                   help="fixed step: -agentstep and host_framerate 0.0138889 (1/72 s per frame), so runs "
                        "repeat; runs faster than real time, so bench fps numbers are meaningless")
    p.add_argument("--out", required=True, help="output path without extension")
    a = p.parse_args()
    if not a.map and not a.demo:
        p.error("--map or --demo is required")
    a.ents_times = []
    for t in (a.ents.split(",") if a.ents else []):
        try:
            float(t)
        except ValueError:
            p.error(f"--ents: {t!r} is not a number of seconds")
        a.ents_times.append(t.strip())
    if a.shot_at is not None:
        try:
            float(a.shot_at)
        except ValueError:
            p.error(f"--shot-at: {a.shot_at!r} is not a number of seconds")
    if len(a.ents_times) + (a.shot_at is not None) > 31:
        p.error("at most 31 --ents/--shot-at times in one run (agent_at holds 32, one is the quit)")
    if a.pause and (a.ents_times or a.shot_at is not None):
        p.error("--pause freezes sv.time, so --ents/--shot-at would never fire; drop --pause")
    if a.demo and (a.ents_times or a.shot_at is not None):
        p.error("--ents/--shot-at need --map (a local server)")
    return a


def weapon_cmds(name):
    if name is None:
        return []
    name = name.lower()
    if name.isdigit():
        n = int(name)
        name = next((k for k, v in WEAPONS.items() if v[1] == n), None)
    name = WEAPON_ALIASES.get(name, name)
    if name not in WEAPONS:
        sys.exit(f"unknown weapon {name!r}; choose from {', '.join(WEAPONS)}")
    give, impulse = WEAPONS[name]
    cmds = ["give s 100", "give n 200", "give r 100", "give c 100"]
    if give:
        cmds.append(f"give {give}")
    cmds.append(f"impulse {impulse}")
    return cmds


def write_cfg(name, lines):
    with open(os.path.join(AGENT_DIR, name), "w") as f:
        f.write("\n".join(lines) + "\n")


def run(args):
    engine = ENGINE if args.renderer == "soft" else os.path.join(os.path.dirname(ENGINE), "glquake")
    if not os.path.exists(engine):
        subprocess.run(["make", "-s", "-C", ROOT], check=True)
    os.makedirs(AGENT_DIR, exist_ok=True)
    out = os.path.abspath(args.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    png, js, log = out + ".png", out + ".json", out + ".log"
    ents_files = {t: f"{out}.ents.{t}.json" for t in args.ents_times}
    shot_state = out + ".shot.json"     # the state of the captured frame (merged into <out>.json)
    for f in (png, js, shot_state, *ents_files.values()):
        if os.path.exists(f):
            os.remove(f)
    tag = f"{os.getpid()}"

    # relative basedir (cwd is ROOT): engine paths are limited to MAX_OSPATH (128) chars
    cmdline = [engine, "-basedir", ".", "-width", str(args.width)]
    if args.game:
        cmdline += ["-game", args.game]
    if args.height:
        cmdline += ["-height", str(args.height)]
    if not args.show:
        cmdline += ["-hidden"]
    if not args.sound:
        cmdline += ["-nosound", "-nocdaudio"]
    if args.fixed:
        # -agentstep: one accepted host frame per main-loop pass on a fake 1/72 s clock
        cmdline += ["-agentstep", "+host_framerate", "0.0138889"]

    if args.demo:
        # timedemo: engine prints "N frames S seconds F fps"; capture a frame half way
        write_cfg(f"agent_d{tag}.cfg", [f"agent_capture {png}"])
        cmdline += ["+timedemo", args.demo, "+agent_sleep", "200", "exec", f"agent_d{tag}.cfg"]
    else:
        # +mlook: hold the pitch given by --angles (without it the view recentres the pitch
        # while the player stands on the ground)
        setup = ["+mlook"]
        if not args.no_god:
            setup.append("god")
        if not args.no_notarget:
            setup.append("notarget")
        setup += weapon_cmds(args.weapon)
        if args.fov:
            setup.append(f"fov {args.fov}")
        if args.nohud:
            setup.append("viewsize 120")
        setpos = ""
        if args.pos:
            ang = " ".join(str(v) for v in args.angles) if args.angles else ""
            setpos = f"setpos {' '.join(str(v) for v in args.pos)} {ang}".strip()
        elif args.angles:
            sys.exit("--angles requires --pos")
        if setpos:
            setup.append(setpos)
        setup += args.cmd
        setup.append(f"agent_sleep {args.settle} exec agent_b{tag}.cfg")
        write_cfg(f"agent_a{tag}.cfg", setup)

        # re-apply the position right before freezing, so falling/sliding doesn't move it
        p2 = []
        if setpos:
            p2.append(setpos)
        if args.pause:
            p2 += ["showpause 0", "pause"]
        p2.append(f"agent_sleep 5 exec agent_c{tag}.cfg")
        write_cfg(f"agent_b{tag}.cfg", p2)

        write_cfg(f"agent_c{tag}.cfg", [
            f"agent_bench {args.bench} {js}",
            f"agent_sleep {args.bench + 2} exec agent_e{tag}.cfg",
        ])
        # timed samples, fired by server time (agent_at). One cfg run right after the map command:
        # the engine keeps only 50 command-line arguments (MAX_NUM_ARGVS)
        timed = []
        for i, t in enumerate(args.ents_times):
            filt = f" {args.ents_filter}" if args.ents_filter else ""
            write_cfg(f"agent_t{i}x{tag}.cfg", [f"agent_ents {ents_files[t]}{filt}"])
            timed.append(f"agent_at {t} exec agent_t{i}x{tag}.cfg")
        if args.shot_at is not None:
            write_cfg(f"agent_s{tag}.cfg", [f"agent_capture {png} {shot_state}"])
            timed.append(f"agent_at {args.shot_at} exec agent_s{tag}.cfg")
        if timed:
            write_cfg(f"agent_q{tag}.cfg", timed)
            timed = ["+exec", f"agent_q{tag}.cfg"]
        last = max([float(t) for t in args.ents_times] + ([float(args.shot_at)] if args.shot_at else []), default=None)

        e = [] if args.shot_at is not None else [f"agent_capture {png} {shot_state}"]
        # quit only after the last timed sample (fires at once if that time has passed)
        e.append(f"agent_at {last} agent_sleep 3 agent_quit" if last is not None else "agent_sleep 3 agent_quit")
        write_cfg(f"agent_e{tag}.cfg", e)

        # con_notifytime -1 hides every notify line, also ones printed in the frame being captured
        # (a negative value can't go on the command line: "-1" would read as an option)
        write_cfg(f"agent_p{tag}.cfg", ["con_notifytime -1"])
        cmdline += ["+scr_conspeed", "100000", "+exec", f"agent_p{tag}.cfg", "+skill", str(args.skill), "+map", args.map,
                    *timed, "+agent_when_ready", "exec", f"agent_a{tag}.cfg"]

    start = time.time()
    demo_re = re.compile(r"(\d+) frames\s+([\d.]+) seconds\s+([\d.]+) fps")
    demo_result = None
    lines = []
    # engine errors that mean the run can't succeed: fail fast instead of waiting for the timeout
    fatal_re = re.compile(r"^(Error: |Host_Error: |Couldn't spawn server |Can't find demo |ERROR: couldn't open|couldn't exec agent_)", re.M)
    fatal = None

    def reader(stream):
        for line in stream:
            lines.append(line)

    with open(log, "w") as logf:
        proc = subprocess.Popen(cmdline, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, errors="replace")
        t = threading.Thread(target=reader, args=(proc.stdout,), daemon=True)
        t.start()
        try:
            while proc.poll() is None:
                m = fatal_re.search("".join(lines[-20:]))
                if m:
                    fatal = "".join(lines[-20:])[m.start():].splitlines()[0]
                    print(f"engine error: {fatal}; see {log}", file=sys.stderr)
                    break
                if args.demo:
                    m = demo_re.search("".join(lines[-5:]))
                    if m:
                        demo_result = {"frames": int(m.group(1)), "seconds": float(m.group(2)),
                                       "fps": float(m.group(3))}
                        time.sleep(0.5)     # let the half-way screenshot finish if pending
                        break
                if time.time() - start > args.timeout:
                    print(f"timeout after {args.timeout}s; see {log}", file=sys.stderr)
                    break
                time.sleep(0.05)
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.wait()
            t.join(timeout=2)
            logf.write("".join(lines))

    for f in os.listdir(AGENT_DIR):
        if f.startswith("agent_") and f.endswith(f"{tag}.cfg"):
            os.remove(os.path.join(AGENT_DIR, f))

    if args.demo:
        if demo_result is None:
            return 1
        result = {"timedemo": dict(demo=args.demo, **demo_result),
                  "screenshot": png if os.path.exists(png) else None, "log": log}
        with open(js, "w") as f:
            json.dump(result, f, indent=2)
        print(json.dumps(result, indent=2))
        return 0

    if not os.path.exists(js):
        print(f"no stats written (engine exit code {proc.returncode}); see {log}", file=sys.stderr)
        return 1
    with open(js) as f:
        result = json.load(f)
    result["screenshot"] = png if os.path.exists(png) else None
    result["log"] = log
    # "state" describes the screenshot's frame; the state at the end of the bench is kept
    # as "bench_state"
    if os.path.exists(shot_state):
        with open(shot_state) as f:
            shot = json.load(f)["state"]
        os.remove(shot_state)
        result["bench_state"] = result.get("state")
        result["state"] = shot
    if ents_files:
        result["ents"] = {t: (f if os.path.exists(f) else None) for t, f in ents_files.items()}
    if args.fixed:
        result["fixed_step"] = 0.0138889
    with open(js, "w") as f:
        json.dump(result, f, indent=2)
    print(json.dumps(result, indent=2))
    if ents_files and None in result["ents"].values():
        return 1
    return 0 if result["screenshot"] else 1


if __name__ == "__main__":
    sys.exit(run(parse_args()))
