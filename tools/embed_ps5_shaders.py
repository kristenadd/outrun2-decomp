"""Embed maintained PS5 GLSL sources for a self-contained native executable."""
from pathlib import Path
import sys
root=Path(__file__).resolve().parents[1]
output=Path(sys.argv[1])
output.parent.mkdir(parents=True,exist_ok=True)
text=['#pragma once\nnamespace outrun::ps5_runtime::gl_shaders {\n']
# vs_uber: the Switch build's vertex uber shader (the recovered PC vertex programs on the GPU),
# specialised per program by the GLES device (gl_d3d9.cpp).
for name,path in [('ps11','ps5/shaders/pc_ps11_uber_fsh.glsl'),('ps14','ps5/shaders/pc_ps14_uber_fsh.glsl'),('ffp','ps5/shaders/pc_ffp_fsh.glsl'),
                  ('vs_uber','switch/shaders/pc_vs_uber_vsh.glsl')]:
    shader=(root/path).read_text().replace('#version 460','#version 450')
    assert ')OR2GLSL"' not in shader
    text.append(f'inline constexpr const char* {name}=R"OR2GLSL({shader})OR2GLSL";\n')
text.append('}\n')
output.write_text(''.join(text))
