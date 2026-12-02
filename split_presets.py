# Splits DefaultPresets.txt into SKSE/Plugins/NBCPP/Presets/<Region>/<Name>.txt (used by the GitHub build)
import os, sys
src = sys.argv[1] if len(sys.argv) > 1 else "DefaultPresets.txt"
dst = sys.argv[2] if len(sys.argv) > 2 else os.path.join("package", "SKSE", "Plugins", "NBCPP", "Presets")
current, lines, count = None, [], 0
def flush():
    global count
    if current:
        path = os.path.join(dst, *current.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write("".join(lines))
        count += 1
with open(src, encoding="utf-8") as f:
    for line in f:
        if line.startswith("===== ") and line.rstrip().endswith(" ====="):
            flush()
            current, lines = line.strip()[6:-6].strip(), []
        elif current:
            lines.append(line)
flush()
print(f"{count} presets written to {dst}")
if count == 0:
    sys.exit(1)
