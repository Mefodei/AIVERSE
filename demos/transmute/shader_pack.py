"""Pack the single SDR ImGui program for the AIVERSE WebGPU backend.

The WGSL below mirrors kImGuiVS and kImGuiFS with no GLSL prelude. The
vertex transform follows tools/webgpu/glsl_webgpu_spv.cpp. Texture and
sampler use the split bindings from tools/webgpu/wgsl_corpus.py.
"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[2]
# vk::glslTextHash(vk::translateGlsl(body, vertex, false)), checked by --verify.
PAIR = "8fd43dc283804f41-6f93bb18d5b1ee9c"
UNIFORMS = """struct U0 {
    proj: mat4x4<f32>,
    params: vec4<f32>,
}
@group(0) @binding(0) var<uniform> u: U0;
"""
VERTEX = UNIFORMS + """
struct Vertex {
    @builtin(position) position: vec4<f32>,
    @location(0) uv: vec2<f32>,
    @location(1) color: vec4<f32>,
}
@vertex
fn main(@location(0) pos: vec2<f32>, @location(1) uv: vec2<f32>,
        @location(2) color: vec4<f32>) -> Vertex {
    let p = u.proj * vec4<f32>(pos, 0.0, 1.0);
    return Vertex(vec4<f32>(p.x, -p.y, (p.z + p.w) * 0.5, p.w), uv, color);
}
"""
FRAGMENT = UNIFORMS + """
@group(0) @binding(8) var tex: texture_2d<f32>;
@group(1) @binding(8) var smp: sampler;
@fragment
fn main(@location(0) uv: vec2<f32>, @location(1) color: vec4<f32>) -> @location(0) vec4<f32> {
    var t = textureSample(tex, smp, uv);
    if (u.params.x > 0.5) {
        t = vec4<f32>(1.0, 1.0, 1.0, t.r);
    }
    return color * t;
}
"""
VERIFY = """
#include "engine/render/Shaders.h"
#include "engine/gfx/vulkan/VkGlslText.h"
#include "engine/gfx/webgpu/WgslPack.h"
#include <fstream>
#include <iterator>
int main(int, char** argv) {
    using namespace aiverse::render::shaders;
    using namespace aiverse::gfx::vk;
    using namespace aiverse::gfx::webgpu;
    std::ifstream in(argv[1], std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), {}};
    WgslPack pack;
    WgslProgramSource program;
    const auto vs = glslTextHash(translateGlsl(kImGuiVS, true, false));
    const auto fs = glslTextHash(translateGlsl(kImGuiFS, false, false));
    if (!pack.parse(bytes) || !pack.program(vs, fs, program)) return 1;
    auto v = parseWgslBindings(program.vertex()), f = parseWgslBindings(program.fragment());
    using K = WgslBinding::Kind;
    auto uniform = [](const WgslBinding& b) {
        return b.group == 0 && b.binding == 0 && b.kind == K::Uniform;
    };
    return !(v.size() == 1 && f.size() == 3 && uniform(v[0]) && uniform(f[0])
        && f[1].group == 0 && f[1].binding == kTextureBinding0 && f[1].kind == K::Texture
        && f[2].group == 1 && f[2].binding == kTextureBinding0 && f[2].kind == K::Sampler);
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--verify", action="store_true", help="Check with Naga and the native C++20 RHI")
    args = parser.parse_args()
    sys.path.insert(0, str(ROOT / "tools/webgpu"))
    from wgsl_pack import read_base, write_pack

    output = args.out.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        folder = Path(tmp)
        modules = [VERTEX.encode("ascii"), FRAGMENT.encode("ascii")]
        key = (b"P", *PAIR.encode("ascii").split(b"-"))
        records = [b"AIVERSE-WGSL 2\n"]
        for source in modules:
            records.extend([f"M {len(source)}\n".encode("ascii"), source])
        records.append(b" ".join(key) + b" 0 1\n")
        pack = folder / "shaders.wgslpack"
        write_pack(pack, b"".join(records))
        if read_base(pack) != (modules, {key: (0, 1)}):
            raise ValueError("Invalid ImGui shader pack")
        if args.verify:
            for stage, source in zip(("vert", "frag"), modules):
                module = folder / f"{PAIR}.{stage}.wgsl"
                module.write_bytes(source)
                subprocess.run(["naga", module], check=True)
            test = folder / "check"
            subprocess.run(["c++", "-std=c++20", "-I.", "engine/gfx/vulkan/VkGlslText.cpp",
                            "-x", "c++", "-", "-o", test], cwd=ROOT, input=VERIFY,
                           text=True, check=True)
            subprocess.run([test, pack], check=True)
        pack.replace(output)


if __name__ == "__main__":
    main()
