#!/usr/bin/env python3
"""Looks for vulnerabilities in the components of the firmware that nobody has assessed yet, see vendor/CVES.md.

Asks osv.dev for the versions that are used, and NVD for everything new that mentions a component, because
OSV does not know all of them.

Usage: tools/check-cves.py            shows them, exit code is 1 if there are any
       tools/check-cves.py --issues   opens an issue on GitHub for each, for .github/workflows/check-cves.yaml
"""
import datetime
import json
import os
import pathlib
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
MAX_ISSUES = 10  # At once, the others follow the next day.
DAYS = 119  # NVD does not allow more than 120.


def version(file, pattern):
    return re.search(pattern, (ROOT / file).read_text()).group(1)


def littlefs_version():
    # The last part of the version is not in the source.
    v = int(version("vendor/libs/vfs-fs-lfs/littlefs/lfs.h", r"#define LFS_VERSION (0x[0-9a-f]+)"), 16)
    return f"v{v >> 16}.{v & 0xffff}.0"


# Component, repository, tags. LwIP 1.4 is not in OSV, so look for everything in later versions too.
OSV = (
    (
        "Mongoose",
        "https://github.com/cesanta/mongoose",
        [version("vendor/libs/mongoose/include/mongoose7/mongoose.h", r'MG_VERSION "([\d.]+)"')],
    ),
    (
        "mbedTLS",
        "https://github.com/Mbed-TLS/mbedtls",
        ["v" + version("vendor/libs/mbedtls/mbedtls/include/mbedtls/build_info.h", r'VERSION_STRING +"([\d.]+)"')],
    ),
    (
        "ESP-IDF",
        "https://github.com/espressif/esp-idf",
        [version("vendor/mongoose-os/tools/docker/esp32/Dockerfile", r"IDF_VERSION=(v[\d.]+)")],
    ),
    ("littlefs", "https://github.com/littlefs-project/littlefs", [littlefs_version()]),
    (
        "lwIP",
        "https://github.com/lwip-tcpip/lwip",
        ["STABLE-1_4_1", "STABLE-2_0_3_RELEASE", "STABLE-2_1_3_RELEASE", "STABLE-2_2_1_RELEASE"],
    ),
)
# Component, what to search for, what the description has to contain.
NVD = (
    ("lwIP", "lwIP", r"\blwIP\b"),
    ("mbedTLS", "Mbed TLS", r"\bMbed[ -]?TLS (\d|before|through|prior|versions?)"),
    ("Mongoose", "Mongoose", r"Cesanta|Mongoose (OS|Web Server|Embedded)"),
    ("ESP-IDF", "ESP-IDF", r"\bES[PF]-IDF\b"),
    ("ESP8266 SDK", "ESP8266", r"ESP8266.*SDK|SDK.*ESP8266"),
    ("littlefs", "littlefs", r"\blittlefs\b"),
    ("SPIFFS", "SPIFFS", r"\bSPIFFS\b"),
    ("HomeKit ADK", "HomeKit", r"HomeKit.*(ADK|Development Kit|Accessory Protocol)"),
    ("qrcode.js", "qrcodejs", r"qrcodejs"),
)


def fetch(url, data=None):
    req = urllib.request.Request(url, data and json.dumps(data).encode(), {"User-Agent": "check-cves"})
    for attempt in range(5):
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                return json.load(r)
        except (OSError, ValueError) as e:
            # NVD often is overloaded.
            if attempt == 4 or (isinstance(e, urllib.error.HTTPError) and e.code == 404):
                raise
            time.sleep(10 * (attempt + 1))


def assessed():
    return set(re.findall(r"^\| \[?([A-Z]+-\d{4}-\d+)", (ROOT / "vendor/CVES.md").read_text(), re.M))


def check_osv(name, repo, tags, found):
    for tag in tags:
        # A tag that does not exist would look as if there were no problems.
        subprocess.run(["git", "ls-remote", "--exit-code", repo, f"refs/tags/{tag}"], check=True, stdout=subprocess.DEVNULL)
        query = {"version": tag, "package": {"name": repo, "ecosystem": "GIT"}}
        while True:
            res = fetch("https://api.osv.dev/v1/query", query)
            for v in res.get("vulns", []):
                text = v.get("details") or v.get("summary") or ""
                found.setdefault(v["id"], (name, f"https://osv.dev/vulnerability/{v['id']}", text))
            if not res.get("next_page_token"):
                break
            query["page_token"] = res["next_page_token"]


def fixed_already(cve, found, known):
    """OSV knows which versions of a component have the problem, and ours does not."""
    try:
        v = fetch(f"https://api.osv.dev/v1/vulns/{cve}")
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return False
        raise
    ranges = [r for a in v.get("affected", []) for r in a.get("ranges", [])]
    if any("last_affected" in e for r in ranges for e in r["events"]):
        return False  # Only the last version is known, not the fix. OSV does not find those by version.
    repos = {r.get("repo", "").removesuffix(".git").lower() for r in ranges}
    return cve not in found and bool(repos) and repos <= known


def check_nvd(name, keyword, pattern, found, done, osv, known):
    now = datetime.datetime.now(datetime.timezone.utc)
    fmt = "%Y-%m-%dT%H:%M:%S.000"
    args = {
        "keywordSearch": keyword,
        "pubStartDate": (now - datetime.timedelta(DAYS)).strftime(fmt),
        "pubEndDate": now.strftime(fmt),
        "resultsPerPage": 2000,
    }
    res = fetch(f"https://services.nvd.nist.gov/rest/json/cves/2.0?{urllib.parse.urlencode(args)}")
    for v in res["vulnerabilities"]:
        cve = v["cve"]
        text = next((d["value"] for d in cve["descriptions"] if d["lang"] == "en"), "")
        if cve["id"] in found or cve["id"] in done or cve.get("vulnStatus") == "Rejected":
            continue
        if not re.search(pattern, text, re.I | re.S):
            continue
        if fixed_already(cve["id"], osv, known):
            print(f"{cve['id']}: {name}, not in the version that is used")
            continue
        found[cve["id"]] = (name, f"https://nvd.nist.gov/vuln/detail/{cve['id']}", text)


def open_issues(new):
    repo = os.environ["GITHUB_REPOSITORY"]
    out = subprocess.check_output(
        ["gh", "issue", "list", "-R", repo, "--state", "all", "--label", "security", "--limit", "1000", "--json", "title"],
        text=True,
    )
    known = {i["title"].split(":")[0] for i in json.loads(out)}
    todo = [i for i in new if i not in known]
    for i in todo[:MAX_ISSUES]:
        name, url, text = new[i]
        # Written by others: in a block, so that it cannot contain links or mention anyone.
        text = text[:3000].replace("```", "'''")
        body = (
            f"New vulnerability that may affect **{name}**: {url}\n\n```text\n{text}\n```\n\n"
            "- [ ] Is this code a part of the firmware, and can it be reached?\n"
            "- [ ] If so: update or patch it, and make a release\n"
            "- [ ] Add a line to `vendor/CVES.md`, otherwise it is only remembered by this issue\n"
        )
        args = ["--label", "security", "--assignee", repo.split("/")[0]]
        subprocess.run(["gh", "issue", "create", "-R", repo, "-t", f"{i}: {name}", "-b", body, *args], check=True)
    print(f"{len(todo)} new, {len(new) - len(todo)} have an issue already")


def main():
    done, found, errors, known = assessed(), {}, [], set()

    def attempt(func, *args):
        try:
            func(*args)
            return True
        except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as e:
            errors.append(f"{args[0]}: {type(e).__name__}: {e}")

    for name, repo, tags in OSV:
        # Not for LwIP: OSV does not know the version that we have.
        if attempt(check_osv, name, repo, tags, found) and name != "lwIP":
            known.add(repo.lower())
    osv = set(found)
    for i, args in enumerate(NVD):
        if i:
            time.sleep(6.5)  # 5 requests in 30 seconds are allowed.
        attempt(check_nvd, *args, found, done, osv, known)
    new = {i: v for i, v in sorted(found.items()) if i not in done}
    for i, (name, url, text) in new.items():
        print(f"\n{i}: {name}, {url}\n  {' '.join(text.split())[:300]}")
    print(f"\n{len(found)} found, {len(new)} not assessed, {len(done)} in the list")
    if "--issues" in sys.argv[1:]:
        if new:
            open_issues(new)
        new = {}
    for e in errors:
        print(f"Incomplete: {e}", file=sys.stderr)
    sys.exit(1 if new or errors else 0)


if __name__ == "__main__":
    main()
