using System.Collections.Generic;
using System.Linq;

namespace OpenHOI3.Content.Shaders;

public sealed record CFxEffect(IReadOnlyList<CFxVariable> Variables, IReadOnlyList<CFxSampler> Samplers,
	IReadOnlyList<CFxStruct> Structs, IReadOnlyList<CFxFunction> Functions, IReadOnlyList<CFxTechnique> Techniques,
	IReadOnlyList<string> Problems)
{
	public CFxStruct? Struct(string name) => Structs.FirstOrDefault(candidate => candidate.Name == name);

	public CFxFunction? Function(string name) => Functions.LastOrDefault(candidate => candidate.Name == name);

	public CFxTechnique? Technique(string name) => Techniques.FirstOrDefault(candidate => candidate.Name == name);
}
