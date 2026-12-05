"""Report SDK symbol coverage using local ELF files; never upload firmware."""
import argparse
import pathlib
import subprocess

def symbol_rows(path):
    output = subprocess.check_output(["readelf", "-Ws", str(path)], text=True)
    for line in output.splitlines():
        fields = line.split()
        if len(fields) >= 8 and fields[0].rstrip(":").isdigit():
            yield fields[6], fields[4], fields[7].split("@")[0]

def compare(objects, providers):
    required = {name for obj in objects for section, _, name in symbol_rows(obj)
                if section == "UND" and name.startswith("ak_")}
    exported = {name for provider in providers for section, binding, name in symbol_rows(provider)
                if section != "UND" and binding in ("GLOBAL", "WEAK")}
    return required, required & exported, required - exported

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("objects", type=pathlib.Path)
    parser.add_argument("providers", type=pathlib.Path, nargs="+")
    args = parser.parse_args()
    objects = sorted(args.objects.glob("*.o"))
    if not objects:
        parser.error("No object files found")
    required, present, missing = compare(objects, args.providers)
    if not required:
        parser.error("No SDK references found")
    print(f"Required: {len(required)}; present: {len(present)}; missing: {len(missing)}")
    for name in sorted(missing):
        print(name)
    print("Symbol names only; not ABI validation.")
    raise SystemExit(bool(missing))
