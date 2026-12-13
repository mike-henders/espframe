#!/usr/bin/env python3
"""On-device test of the microSD photo cache (demo build), over the frame's web API.

    python3 scripts/test_photo_cache.py <frame IP or hostname> [--no-reboot]

Needs a frame running a build with sd_photo_cache and its demo-build entities
(Photo Cache Limit/Files/Used/Hits/Evictions/Status/Last Hit/Newest). Uses only
HTTP, so no USB connection (and no reset from opening the serial port).

1. Hit: "Photos: Previous" re-shows a photo; it must come from the card (hit
   count up) and become the most recently shown entry.
2. Eviction: the limit drops below what is cached; the cache must shrink to
   <= 90% of the limit, the eviction count must rise, and the photo just shown
   must survive (least recently shown go first).
3. Reboot (skip with --no-reboot): after a restart the index is rebuilt from
   the card with the photo shown in step 1 still the most recent (mtime).

The original limit and slideshow interval are put back at the end, pass or fail.
"""
import argparse
import json
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

INTERVAL = "Photos: Slideshow Interval"
FAST_INTERVAL = "10 seconds"
LIMIT = "Photo Cache Limit"
SENSOR_PERIOD_S = 5  # update_interval of the cache sensors in the demo build


class Frame:
    def __init__(self, host):
        self.base = f"http://{host}"

    def _url(self, domain, name, action=""):
        return f"{self.base}/{domain}/{urllib.parse.quote(name, safe='')}{action}"

    def get(self, domain, name):
        with urllib.request.urlopen(self._url(domain, name), timeout=5) as r:
            return json.load(r)

    def post(self, domain, name, action):
        req = urllib.request.Request(self._url(domain, name, action), data=b"", method="POST")
        with urllib.request.urlopen(req, timeout=5) as r:
            if r.status != 200:
                raise RuntimeError(f"POST {domain}/{name}{action}: HTTP {r.status}")

    def num(self, name):
        return float(self.get("sensor", f"Photo Cache {name}")["value"])

    def text(self, name):
        return self.get("text_sensor", f"Photo Cache {name}")["value"]

    def newest(self):
        v = self.text("Newest")
        return v.split(",") if v else []

    def limit_mb(self):
        return int(float(self.get("number", LIMIT)["value"]))

    def set_limit_mb(self, mb):
        self.post("number", LIMIT, f"/set?value={int(mb)}")

    def interval(self):
        return self.get("select", INTERVAL)["state"]

    def set_interval(self, option):
        self.post("select", INTERVAL, f"/set?option={urllib.parse.quote(option)}")

    def press(self, name):
        self.post("button", name, "/press")


def wait_for(what, check, timeout_s, every_s=1.0):
    end = time.time() + timeout_s
    last_err = None
    while time.time() < end:
        try:
            result = check()
            if result:
                return result
        except (urllib.error.URLError, OSError, KeyError, ValueError) as e:
            last_err = e
        time.sleep(every_s)
    raise AssertionError(f"timed out after {timeout_s}s waiting for {what}" + (f" ({last_err})" if last_err else ""))


class Results:
    def __init__(self):
        self.failed = 0

    def check(self, ok, msg):
        print(("PASS " if ok else "FAIL ") + msg)
        if not ok:
            self.failed += 1
        return ok


def ensure_cached(f, orig_interval):
    """Eviction needs more than the 4 MB minimum limit on the card. Fill first,
    so the photo hit in step 1 isn't pushed down by a run of new downloads."""
    used = f.num("Used")
    if used > 4.5:
        return
    print(f"only {used:.1f} MB cached; downloading more at a {FAST_INTERVAL} interval")
    f.set_interval(FAST_INTERVAL)
    try:
        wait_for("more than 4.5 MB cached", lambda: f.num("Used") > 4.5, 300, 5)
    finally:
        f.set_interval(orig_interval)


def test_hit(f, res):
    print("\n[1] Cache hit on a re-shown photo")
    # "Previous" only goes back through photos shown since boot; after a fresh
    # start there are none, so advance with "Next" first when it can't.
    hits = hits0 = f.num("Hits")
    before = f.newest()
    for attempt in range(3):
        f.press("Photos: Previous")
        try:
            hits = wait_for("hit count to rise", lambda: (h := f.num("Hits")) > hits0 and h, 15)
            break
        except AssertionError:
            print("     no previous photo yet; pressing Next and trying again")
            before = f.newest()
            f.press("Photos: Next")
            time.sleep(20)
    key = f.text("Last Hit")
    res.check(hits > hits0, f"hits {hits0:.0f} -> {hits:.0f}")
    res.check(len(key) == 16, f"last hit key {key!r}")
    newest = wait_for("hit to show as most recent", lambda: (n := f.newest()) and n[0] == key and n, 15)
    res.check(newest[0] == key, f"hit {key} is now the most recently shown (was position "
              f"{before.index(key) + 1 if key in before else '>' + str(len(before))})")
    return key


def test_eviction(f, res, keep_key):
    print("\n[2] Eviction past the limit")
    used = f.num("Used")
    files0, evictions0 = f.num("Files"), f.num("Evictions")
    limit = 4 if used < 9 else int(used / 2)
    print(f"     cached {used:.1f} MB in {files0:.0f} files; setting the limit to {limit} MB")
    f.set_limit_mb(limit)
    time.sleep(SENSOR_PERIOD_S + 2)
    used1, files1, ev1 = f.num("Used"), f.num("Files"), f.num("Evictions")
    res.check(used1 <= limit * 0.9 + 0.01, f"cache {used:.2f} -> {used1:.2f} MB (target <= {limit * 0.9:.2f} MB)")
    res.check(ev1 > evictions0, f"evictions {evictions0:.0f} -> {ev1:.0f}, files {files0:.0f} -> {files1:.0f}")
    res.check(keep_key in f.newest(), f"recently shown {keep_key} survived eviction")


def test_reboot(f, res, keep_key):
    print("\n[3] Index survives a restart")
    files0 = f.num("Files")
    f.press("Device: Reboot Screen")
    time.sleep(10)
    status = wait_for('status "Ready" after the restart', lambda: (s := f.text("Status")) == "Ready" and s, 180, 3)
    res.check(status == "Ready", "card mounted after the restart")
    time.sleep(SENSOR_PERIOD_S + 1)
    files1 = f.num("Files")
    res.check(files1 >= files0 > 0, f"index has {files1:.0f} files after the restart ({files0:.0f} before)")
    newest = f.newest()
    res.check(keep_key in newest, f"{keep_key} still among the most recent after the restart (order from mtime)")
    res.check(f.num("Hits") >= 0, "web API back")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("host")
    ap.add_argument("--no-reboot", action="store_true", help="skip the restart test")
    args = ap.parse_args()
    f = Frame(args.host)
    res = Results()

    status = f.text("Status")
    if status != "Ready":
        print(f'Photo Cache Status is "{status}", not "Ready": no card, or still mounting')
        return 2
    orig_limit, orig_interval = f.limit_mb(), f.interval()
    print(f"frame {args.host}: limit {orig_limit} MB, interval {orig_interval}, "
          f"{f.num('Files'):.0f} files / {f.num('Used'):.1f} MB cached")
    try:
        ensure_cached(f, orig_interval)
        key = test_hit(f, res)
        test_eviction(f, res, key)
        # Raise the limit before restarting so the reboot test isn't also an eviction test.
        f.set_limit_mb(orig_limit)
        if not args.no_reboot:
            test_reboot(f, res, key)
    except AssertionError as e:
        res.check(False, str(e))
    finally:
        try:
            wait_for("web API", lambda: f.limit_mb() is not None, 120, 3)
            f.set_limit_mb(orig_limit)
            f.set_interval(orig_interval)
            print(f"\nrestored: limit {f.limit_mb()} MB, interval {f.interval()}")
        except Exception as e:  # report, don't hide the test result
            print(f"\nWARNING: could not restore settings (limit {orig_limit} MB, interval {orig_interval}): {e}")
            res.failed += 1
    print("\nphoto cache device test: " + ("PASSED" if not res.failed else f"FAILED ({res.failed})"))
    return 1 if res.failed else 0


if __name__ == "__main__":
    sys.exit(main())
