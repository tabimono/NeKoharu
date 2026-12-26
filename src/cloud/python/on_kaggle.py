"""Tsurugi's edit models on Kaggle: a notebook run that draws every sheet of the dataset attached to it, on each of the GPUs there."""

import glob
import os
import subprocess
import sys
import zlib

LIB = "/tmp/tsurugi"
OUT = "/kaggle/working"
FOUND = glob.glob("/kaggle/input/**/plan.json", recursive=True)
AT = os.path.dirname(FOUND[0]) if FOUND else ""


def main():
    """Puts what's needed there, then a process a GPU."""
    sys.path.insert(0, AT)
    import draw

    model = os.path.basename(glob.glob(f"{AT}/*.model")[0])[: -len(".model")]
    draw.build(LIB)
    subprocess.run([sys.executable, "-m", "pip", "install", "-q", "--no-deps", "--target", f"{LIB}/python", "nvidia-cuda-runtime==13.3.29", "nvidia-cublas==13.5.1.27"], check=True)
    paths = draw.fetch(model, f"{LIB}/weights")
    gpus = len(subprocess.run(["nvidia-smi", "-L"], capture_output=True, text=True, check=True).stdout.splitlines())
    running = [
        subprocess.Popen([sys.executable, __file__, str(i), str(gpus), model, *paths], env={**os.environ, "CUDA_VISIBLE_DEVICES": str(i), "PYTHONPATH": f"{LIB}/python:{AT}"})
        for i in range(gpus)
    ]
    sys.exit(max([p.wait() for p in running]))


def draws(own, of, model, paths):
    import draw

    sheets = sorted(glob.glob(f"{AT}/*.sheet"))[own::of]
    if not sheets:
        return
    on = draw.Model(LIB, model, paths)
    for path in sheets:
        name = os.path.basename(path)[: -len(".sheet")]
        with open(path, "rb") as f:
            made = on.draw(zlib.decompress(f.read()))
        with open(f"{OUT}/{name}.drawn", "wb") as f:
            f.write(zlib.compress(made, 6))
        print(name, flush=True)


if len(sys.argv) > 3 and sys.argv[1].isdigit():
    draws(int(sys.argv[1]), int(sys.argv[2]), sys.argv[3], sys.argv[4:])
else:
    main()
