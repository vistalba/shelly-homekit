#!/usr/bin/env python3
"""Checks pins and components of all models.

shelly_init.cpp of each model is compiled for the host with its settings from mos.yml and stand-ins for the hardware
(stub.hpp) and run with and without add-on, in all modes etc. What it does (pins, levels, order) must be the same as in
golden/<model>.txt. That is the state of 2.18.1, before the files have been merged.

Usage: test_models.py [--update] [model...]
Names of scenarios: m = system mode, i = input mode, l = legacy layout, a = add-on (0 none, 1 no sensors, 2 1-Wire, 3 DHT)
"""
import concurrent.futures, difflib, glob, os, re, shutil, subprocess, sys, tempfile
import yaml

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
MOS = yaml.safe_load(open(f"{ROOT}/mos.yml"))
MODELS = [m[1] for c in MOS["conds"] if (m := re.fullmatch(r'build_vars.MODEL == "(\w+)"', c["when"]))]
KEYS = re.compile(r"GPIO|^(LED|BTN)_|^PM_|NOISY|^ADC")


def model(name):
    cdefs, schema, sources = dict(MOS["cdefs"]), list(MOS["config_schema"]), [f"src/{name}"]
    for c in MOS["conds"]:
        if c["when"] == f'build_vars.MODEL == "{name}"':
            a = c["apply"]
            cdefs.update(a.get("cdefs", {}))
            schema += a.get("config_schema", [])
            sources += a.get("sources", [])
    files = []
    for x in sources:
        if re.match(r"src/Shelly", x):
            files += [x] if x.endswith(".cpp") else sorted(glob.glob(f"{x}/*.cpp", root_dir=ROOT))
    return cdefs, schema, sources, files


def run(name, tmp):
    cdefs, schema, sources, files = model(name)
    d = f"{tmp}/{name}"
    os.makedirs(d)
    values = {e[0]: e[-1] if not isinstance(e[-1], dict) else (e[2] if len(e) > 3 else None) for e in schema}
    with open(f"{d}/config.gen.hpp", "w") as f:
        for key, typ in ((e[0], e[1]) for e in schema):
            if typ in ("sw", "in", "lb", "gdo", "wc", "led") and "." not in key:
                f.write(f"CFG_GET({typ}, {key})\n#define MGOS_CONFIG_HAVE_{key.upper()}\n")
                if typ == "sw":
                    f.write(f"static inline int mgos_sys_config_get_{key}_in_mode() {{ return s.in_mode; }}\n")
        if "led" not in values:
            # Not abstract, comes with a library.
            f.write("CFG_GET(led, led)\n")
        for key, v in values.items():
            if key.startswith("bl0937") and isinstance(v, (int, float)):
                f.write(f"static inline float mgos_sys_config_get_{key.replace('.', '_')}() {{ return {v}; }}\n")
    common = open(f"{ROOT}/src/shelly_common.hpp").read()
    with open(f"{d}/enums.gen.hpp", "w") as f:
        f.write("\n".join(re.findall(r"^#define SHELLY_HAP_AID.*$", common, re.M)) + "\n")
        for e in ("Mode", "InMode"):
            f.write(re.search(rf"^enum class {e} \{{.*?^\}};\n", common, re.M | re.S)[0])
    # All other headers are replaced.
    for h in glob.glob(f"{ROOT}/src/shelly_init_*.hpp"):
        shutil.copy(h, d)
    for src in files + [h for h in glob.glob(f"{d}/shelly_init_*.hpp")]:
        for h in re.findall(r'#include "([^"]+)"', open(os.path.join(ROOT, src)).read()):
            if not os.path.exists(f"{d}/{h}"):
                with open(f"{d}/{h}", "w") as f:
                    f.write('#include "stub.hpp"\n')
    defs = [f"-D{k}={v}" for k, v in cdefs.items() if re.fullmatch(r"-?\w+", str(v))]
    if "src/mock/pwm" not in sources:
        defs.append("-DMGOS_HAVE_ADC=1")  # From a library that all devices have.
    defs.append(f"-DSDA={values.get('i2c.sda_gpio', -1)}")
    cmd = ["g++", "-std=c++17", "-O1", "-Wall", "-Werror", "-fsanitize=address,undefined", f"-I{d}", f"-I{HERE}", *defs]
    subprocess.run([*cmd, f"{HERE}/main.cpp", *files, "-o", f"{d}/run"], check=True, cwd=ROOT)
    out = subprocess.run([f"{d}/run"], check=True, capture_output=True, text=True, env={"ASAN_OPTIONS": "detect_leaks=0"}).stdout
    head = [f"{k}: {v}" for k, v in sorted(cdefs.items()) if KEYS.search(k)]
    head += [f"{k}: {v}" for k, v in sorted(values.items()) if "gpio" in k or k.startswith("bl0937")]
    return "\n".join(head) + "\n" + out


def conflicts(name, out):
    """Pins that are used by more than one input or output."""
    res = set()
    for scenario in re.findall(r"^peripherals \[(.*?)\]\n((?:  .*\n)*)", out, re.M):
        # Pins of that revision of Plus 2PM are different, no other model has it.
        if all("new-revision" in s for s in scenario[0].split()) and name != "ShellyPlus2PM":
            continue
        pins = {}
        for who, pin in re.findall(r"^  ((?:input|output) \d+): (?:\w+, )?GPIO (\d+)", scenario[1], re.M):
            pins.setdefault(pin, []).append(who)
        res |= {f"GPIO {p}: {', '.join(w)}" for p, w in pins.items() if len(w) > 1}
    return sorted(res)


def main():
    args = sys.argv[1:]
    update = "--update" in args
    names = [a for a in args if a != "--update"] or MODELS
    failed = []
    with tempfile.TemporaryDirectory() as tmp, concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as ex:
        for name, out in zip(names, ex.map(lambda n: run(n, tmp), names)):
            p = f"{HERE}/golden/{name}.txt"
            if update:
                open(p, "w").write(out)
            want = open(p).read() if os.path.exists(p) else ""
            ok = out == want and "CRASH" not in out
            clash = conflicts(name, out)
            ok = ok and not clash
            print("PASS" if ok else "FAIL", name, *clash)
            if not ok:
                failed.append(name)
                sys.stdout.writelines(list(difflib.unified_diff(want.splitlines(1), out.splitlines(1), "expected", "actual"))[:60])
    known = {os.path.basename(p)[:-4] for p in glob.glob(f"{HERE}/golden/*.txt")}
    if names == MODELS and known != set(MODELS):
        failed.append("models")
        print("FAIL models are missing or not tested:", known ^ set(MODELS))
    print(f"{len(failed)} failed" if failed else f"All {len(names)} models are good")
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
