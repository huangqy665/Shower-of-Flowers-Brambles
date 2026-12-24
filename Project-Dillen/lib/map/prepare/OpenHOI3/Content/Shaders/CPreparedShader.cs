using System.Collections.Generic;

namespace OpenHOI3.Content.Shaders;

public sealed record CPreparedShader(string Technique, string Pass, string Vertex, string Fragment, IReadOnlyList<CShaderUniform> Uniforms,
	IReadOnlyList<CShaderTexture> Textures, IReadOnlyList<CShaderVertexInput> Inputs, IReadOnlyList<CFxPassState> States,
	IReadOnlyList<string> Problems);
