"""Tsurugi's edit models on Modal: a container a model, which starts when it's asked and ends once nothing was for a while."""

import os

import modal
from fastapi import Request, Response

HERE = os.path.dirname(os.path.abspath(__file__))
FILES = ["draw.py", "plan.json", "diffusion.c", "stable-diffusion.h", "result.c", "result.h"]
AT = "/tsurugi"
WEIGHTS = "/weights"

app = modal.App("tsurugi")
weights = modal.Volume.from_name("tsurugi-weights", create_if_missing=True)
image = modal.Image.from_registry("ubuntu:24.04", add_python="3.12").apt_install("ca-certificates", "gcc", "libc6-dev", "libgomp1").uv_pip_install("fastapi==0.168.5", "nvidia-cuda-runtime==13.3.29", "nvidia-cublas==13.5.1.27")
for name in FILES:
    if os.path.exists(f"{HERE}/{name}"):
        image = image.add_local_file(f"{HERE}/{name}", f"{AT}/{name}", copy=True)
image = image.run_commands(f"cd {AT} && python -c 'import draw; draw.build(\"{AT}/lib\")'").env({"PYTHONPATH": AT})

with image.imports():
    import draw


@app.cls(image=image, gpu=["L4", "A10"], volumes={WEIGHTS: weights}, memory=8192, scaledown_window=120, startup_timeout=1800, timeout=900, max_containers=1)
class Editor:
    model: str = modal.parameter()

    @modal.enter()
    def load(self):
        paths = draw.fetch(self.model, WEIGHTS)
        weights.commit()
        self.on = draw.Model(f"{AT}/lib", self.model, paths)

    @modal.fastapi_endpoint(method="POST", requires_proxy_auth=True)
    async def edit(self, request: Request):
        try:
            return Response(self.on.draw(await request.body()), media_type="application/octet-stream")
        except draw.Failed as e:
            return Response(str(e), status_code=422, media_type="text/plain")


if __name__ == "__main__":
    # Where the models answer, and the environment the app is in, which the client's own command doesn't always say.
    app.deploy()
    print(modal.Cls.from_name("tsurugi", "Editor")(model="flux3-klein").edit.get_web_url())
    print(modal.Environment.from_context().hydrate().name)
