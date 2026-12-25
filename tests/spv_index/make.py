#!/usr/bin/env python3
"""make.py <cases> [broken]: a small shader (SPIR-V text) that chooses between textures like the game's, once with a switch and once
with ifs. With `broken`, one case reads the wrong element, so that the shader must stay as it is."""
import sys

n, broken = int(sys.argv[1]), len(sys.argv) > 2
o = []
p = o.append
p(f"""OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main" %id
OpExecutionMode %main LocalSize 8 8 1
OpDecorate %id BuiltIn GlobalInvocationId
OpDecorate %tex DescriptorSet 0
OpDecorate %tex Binding 0
OpDecorate %smp DescriptorSet 0
OpDecorate %smp Binding 1
OpDecorate %out DescriptorSet 0
OpDecorate %out Binding 2
OpDecorate %out NonReadable
%void = OpTypeVoid
%fn = OpTypeFunction %void
%bool = OpTypeBool
%int = OpTypeInt 32 1
%uint = OpTypeInt 32 0
%float = OpTypeFloat 32
%v2i = OpTypeVector %int 2
%v2u = OpTypeVector %uint 2
%v3u = OpTypeVector %uint 3
%v2f = OpTypeVector %float 2
%v4f = OpTypeVector %float 4
%img = OpTypeImage %float 2D 0 0 0 1 Unknown
%simg = OpTypeSampledImage %img
%smpt = OpTypeSampler
%store = OpTypeImage %float 2D 0 0 0 2 Rgba8
%len = OpConstant %uint {n}
%arr = OpTypeArray %img %len
%parr = OpTypePointer UniformConstant %arr
%pimg = OpTypePointer UniformConstant %img
%psmp = OpTypePointer UniformConstant %smpt
%pstore = OpTypePointer UniformConstant %store
%pin = OpTypePointer Input %v3u
%zero = OpConstant %uint 0
%f0 = OpConstant %float 0
%black = OpConstantComposite %v4f %f0 %f0 %f0 %f0
%middle = OpConstantComposite %v2f %f0 %f0""")
for k in range(n):
    p(f"%i{k} = OpConstant %int {k}")
p("""%tex = OpVariable %parr UniformConstant
%smp = OpVariable %psmp UniformConstant
%out = OpVariable %pstore UniformConstant
%id = OpVariable %pin Input
%main = OpFunction %void None %fn
%entry = OpLabel
%g = OpLoad %v3u %id
%xy = OpVectorShuffle %v2u %g %g 0 1
%at = OpBitcast %v2i %xy
%z = OpCompositeExtract %uint %g 2
%n = OpBitcast %int %z
%s = OpLoad %smpt %smp""")
for k in range(n):
    p(f"%p{k} = OpAccessChain %pimg %tex %i{3 if broken and k == 5 else k}\n%t{k} = OpLoad %img %p{k}")
p("OpSelectionMerge %m None\nOpSwitch %n %none " + " ".join(f"{k} %c{k}" for k in range(n)))
for k in range(n):
    p(f"%c{k} = OpLabel\n%a{k} = OpImageFetch %v4f %t{k} %at Lod %i0\nOpBranch %m")
p("%none = OpLabel\nOpBranch %m\n%m = OpLabel\n%one = OpPhi %v4f %black %none " + " ".join(f"%a{k} %c{k}" for k in range(n)))
p("OpSelectionMerge %e None\nOpSwitch %zero %q0\n%q0 = OpLabel")
for k in range(n):
    if k:
        p(f"%q{k} = OpLabel")
    p(f"%y{k} = OpIEqual %bool %n %i{k}\nOpSelectionMerge %u{k} None\nOpBranchConditional %y{k} %x{k} %q{k + 1}")
    p(f"%x{k} = OpLabel\n%h{k} = OpSampledImage %simg %t{k} %s\n%b{k} = OpImageSampleExplicitLod %v4f %h{k} %middle Lod %f0\nOpBranch %e")
p(f"%q{n} = OpLabel\nOpBranch %e")
for k in range(n):
    p(f"%u{k} = OpLabel\nOpUnreachable")
p(f"%e = OpLabel\n%two = OpPhi %v4f %black %q{n} " + " ".join(f"%b{k} %x{k}" for k in range(n)))
p("""%sum = OpFAdd %v4f %one %two
%o = OpLoad %store %out
OpImageWrite %o %at %sum
OpReturn
OpFunctionEnd""")
print("\n".join(o))
