"""The edit models on a rented GPU: `diffusion.c`, the app's own way to stable-diffusion.cpp, built here and called as the app
calls it on the user's machine. The picture is fitted to a model's grid, and its edit back, by the app."""

import ctypes
import json
import os
import subprocess
import sys
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
# What the library is linked with, in the order they load.
LIBRARIES = ["cudart", "cublasLt", "cublas"]


def plan():
    """The library's archive and each model's files, as the app pins them."""
    with open(f"{HERE}/plan.json", encoding="utf-8") as f:
        return json.load(f)


def build(folder):
    """Puts the library and the app's code over it in `folder`."""
    os.makedirs(folder, exist_ok=True)
    archive = f"{folder}/library.tar.gz"
    urllib.request.urlretrieve(plan()["library"], archive)
    subprocess.run(["tar", "xzf", archive, "-C", folder], check=True)
    os.remove(archive)
    sources = [f"{HERE}/diffusion.c", f"{HERE}/result.c"]
    subprocess.run(["gcc", "-std=gnu2x", "-O2", "-shared", "-fPIC", *sources, "-o", f"{folder}/libdraw.so", "-ldl", "-lpthread"], check=True)


def fetch(model, folder):
    """The paths of the model's files in `folder`, each downloaded first if it isn't there."""

    def one(file):
        path = f"{folder}/{file['repository']}/{file['commit']}/{file['name']}"
        if not os.path.exists(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            url = f"https://huggingface.co/{file['repository']}/resolve/{file['commit']}/{urllib.parse.quote(file['name'])}"
            urllib.request.urlretrieve(url, f"{path}.part")
            os.rename(f"{path}.part", path)
        return path

    with ThreadPoolExecutor(4) as pool:
        return list(pool.map(one, plan()["models"][model]["files"]))


class Failed(Exception):
    pass


class Model:
    """A model loaded from its files' `paths` on the GPU `device`."""

    def __init__(self, folder, model, paths, device="CUDA0"):
        for name in LIBRARIES:
            ctypes.CDLL(find(name), mode=ctypes.RTLD_GLOBAL)
        self.c = c = ctypes.CDLL(f"{folder}/libdraw.so")
        text, handle = ctypes.c_char_p, ctypes.c_int64
        for name, args, gives in [
            ("kh_res_code", [handle], ctypes.c_int32),
            ("kh_res_len", [handle], handle),
            ("kh_res_copy", [handle, ctypes.c_void_p, ctypes.c_size_t], None),
            ("kh_res_free", [handle], None),
            ("kh_sd_open", [text, text], handle),
            ("kh_sd_load", [text] * 6, handle),
            ("kh_sd_edit", [handle, text, text, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_int32, ctypes.c_float, ctypes.c_void_p, ctypes.c_size_t, text, ctypes.c_int32, handle], handle),
        ]:
            f = getattr(c, name)
            f.argtypes, f.restype = args, gives
        opened = c.kh_sd_open(f"{folder}/libstable-diffusion.so".encode(), device.encode())
        if opened:
            self.taken(opened)
        own = plan()["models"][model]
        files = {role: paths[at] for role, at in own["roles"].items()}
        self.lora = files.get("lora", "")
        asked = [files["denoiser"], files["llm"], files.get("vision", ""), files["vae"], own["format"], device]
        self.handle = int.from_bytes(self.taken(c.kh_sd_load(*[a.encode() for a in asked])), "little")

    def taken(self, result):
        code, size = self.c.kh_res_code(result), self.c.kh_res_len(result)
        held = ctypes.create_string_buffer(size)
        self.c.kh_res_copy(result, held, size)
        self.c.kh_res_free(result)
        if code:
            raise Failed(held.raw.decode("utf-8", "replace"))
        return held.raw

    def draw(self, asked):
        """The edit `asked` for: a line of JSON and the picture's RGB pixels. It's its width and height, and its pixels."""
        head, pixels = asked.split(b"\n", 1)
        q = json.loads(head)
        sigmas = (ctypes.c_float * len(q["sigmas"]))(*q["sigmas"])
        return self.taken(self.c.kh_sd_edit(
            self.handle, q["prompt"].encode(), pixels, len(pixels), q["width"], q["height"], q["steps"], q["shift"],
            sigmas, len(sigmas), self.lora.encode(), q["tile"], q["seed"]))


def find(name):
    for folder in sys.path:
        path = f"{folder}/nvidia/cu13/lib/lib{name}.so.13"
        if os.path.exists(path):
            return path
    return f"lib{name}.so.13"
