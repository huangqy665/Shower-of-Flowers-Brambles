using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace OpenHOI3.Content.Shaders;

public sealed record CSpatialShaderAdapter(string VertexDeclarations, string FragmentDeclarations, string PositionCode,
	string FragmentCode, string OutputCode, bool ForceDepthTest, IReadOnlyDictionary<string, string>? VertexParameters,
	string? ArraySampler, string? ArrayCoordinates);

public sealed class CPreparedShaderWriter
{
	private static readonly Regex Swizzle = new("^([xyzw]{1,4}|[rgba]{1,4})$", RegexOptions.Compiled);
	private static readonly Regex IntegerLiteral = new(@"^-?(\d+|0[xX][0-9a-fA-F]+)$", RegexOptions.Compiled);

	private static readonly HashSet<string> Reserved = new(StringComparer.Ordinal)
	{
		"void", "bool", "bvec2", "bvec3", "bvec4", "int", "ivec2", "ivec3", "ivec4", "uint", "uvec2", "uvec3", "uvec4", "float",
		"vec2", "vec3", "vec4", "mat2", "mat3", "mat4", "sampler2D", "isampler2D", "usampler2D", "sampler2DArray", "sampler3D",
		"samplerCube", "samplerExternalOES", "struct", "const", "uniform", "varying", "in", "out", "inout", "flat", "smooth",
		"lowp", "mediump", "highp", "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue",
		"return", "discard", "true", "false", "layout", "attribute", "buffer", "shared", "coherent", "volatile",
		"restrict", "readonly", "writeonly", "atomic_uint", "patch", "subroutine", "noperspective", "precise", "double",
		"common", "partition", "active", "asm", "class", "union", "enum", "typedef", "template", "this", "resource",
		"goto", "inline", "noinline", "public", "static", "extern", "external", "interface", "long", "short", "half",
		"fixed", "unsigned", "superp", "input", "output", "filter", "sizeof", "cast", "namespace", "using", "packed",
		"row_major", "main", "color", "denseId", "texture", "textureLod", "textureProj", "textureGrad", "textureSize", "texelFetch", "mix", "fract",
		"clamp", "step", "smoothstep", "length", "distance", "dot", "cross", "normalize", "reflect", "refract", "inversesqrt",
		"sqrt", "pow", "exp", "exp2", "log", "log2", "abs", "sign", "floor", "ceil", "round", "trunc", "mod", "min", "max",
		"sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "radians", "degrees", "lessThan", "greaterThan",
		"equal", "notEqual", "any", "all", "not", "transpose", "inverse", "determinant", "matrixCompMult", "outerProduct",
		"dFdx", "dFdy", "fwidth", "VERTEX", "UV", "UV2", "COLOR", "CUSTOM0", "CUSTOM1", "CUSTOM2", "CUSTOM3",
		"precision", "invariant", "sample", "centroid", "isnan", "isinf", "packHalf2x16", "unpackHalf2x16",
	};

	private readonly CFxEffect _effect;
	private readonly List<string> _problems = new();
	private readonly Dictionary<string, Symbol> _globals = new(StringComparer.Ordinal);
	private Stack<Dictionary<string, Symbol>> _scopes = new();
	private CFxFunction? _function;

	private readonly record struct Symbol(CFxType Type, int? ArraySize, string Code);

	private readonly record struct Typed(string Code, CFxType Type, int? ArraySize = null);

	private readonly EShaderTarget _target;
	private readonly string? _drawnTexture;

	private const string Drawn = "fx_drawn";

	private readonly IReadOnlyDictionary<string, string>? _device;

	private readonly IReadOnlyDictionary<string, string>? _shared;

	private readonly CSpatialShaderAdapter? _spatialAdapter;

	private CPreparedShaderWriter(CFxEffect effect, EShaderTarget target, string? drawnTexture, IReadOnlyDictionary<string, string>? device,
		IReadOnlyDictionary<string, string>? shared, CSpatialShaderAdapter? spatialAdapter)
	{
		_effect = effect;
		_target = target;
		_drawnTexture = target == EShaderTarget.Canvas ? drawnTexture : null;
		_device = device;
		_shared = shared;
		_spatialAdapter = target == EShaderTarget.Spatial ? spatialAdapter : null;
	}

	private bool Canvas => _target == EShaderTarget.Canvas;

	public static CPreparedShader Write(CFxEffect effect, CFxTechnique technique, CFxPass pass, EShaderTarget target = EShaderTarget.Spatial,
		string? drawnTexture = null, IReadOnlyDictionary<string, string>? device = null, IReadOnlyDictionary<string, string>? shared = null,
		CSpatialShaderAdapter? spatialAdapter = null)
	{
		return new CPreparedShaderWriter(effect, target, drawnTexture, device, shared, spatialAdapter).WritePass(technique, pass);
	}

	public static string Rename(string name) => Reserved.Contains(name) || name.StartsWith("gl_", StringComparison.Ordinal) ? "fx_" + name : name;

	private void Problem(int line, string message) => _problems.Add($"line {line}: {message}");

	private const string Attributes = """
layout(location=0) in vec3 VERTEX;
layout(location=1) in vec2 UV;
layout(location=2) in vec2 UV2;
layout(location=3) in vec4 COLOR;
layout(location=4) in vec4 CUSTOM0;
layout(location=5) in vec4 CUSTOM1;
layout(location=6) in vec4 CUSTOM2;
layout(location=7) in vec4 CUSTOM3;
""";

	private CPreparedShader WritePass(CFxTechnique technique, CFxPass pass)
	{
		var uniforms = new List<CShaderUniform>();
		var textures = new List<CShaderTexture>();
		var inputs = new List<CShaderVertexInput>();
		CFxFunction? Entry(CFxShaderBinding? binding)
		{
			if (binding is null) return null;
			var function = _effect.Function(binding.Function);
			if (function is null) Problem(technique.Line, $"the shader '{binding.Function}' is not a function of the file");
			return function;
		}

		SetStates(pass);
		CFxFunction? vertex = Entry(pass.Vertex);
		CFxFunction? pixel = Entry(pass.Pixel);
		var varyings = new Dictionary<string, CFxType>(StringComparer.Ordinal);
		if (vertex is null)
		{
			varyings["COLOR0"] = CFxType.Vector(EFxBase.Float, 4);
			varyings["TEXCOORD0"] = CFxType.Vector(EFxBase.Float, 2);
		}
		else
		{
			foreach ((string semantic, CFxType type) in Outputs(vertex))
			{
				if (semantic != "POSITION" && IsVarying(semantic))
				{
					varyings[semantic] = type;
				}
			}
		}

		var vertexSource = Stage(true, vertex, pass.Vertex, varyings, uniforms, textures);
		if (vertex is not null && pass.Vertex is not null)
			WriteVertex(vertexSource, vertex, pass.Vertex, varyings, inputs);
		else
			WriteFixedVertex(vertexSource, inputs);

		var fragmentSource = Stage(false, pixel, pass.Pixel, varyings, uniforms, textures);
		if (pixel is not null && pass.Pixel is not null)
			WriteFragment(fragmentSource, pixel, pass.Pixel, varyings);
		else
			WriteFixedFragment(fragmentSource);

		return new CPreparedShader(technique.Name, pass.Name, vertexSource.ToString(), fragmentSource.ToString(),
			uniforms.DistinctBy(uniform => uniform.FxName).ToArray(), textures.DistinctBy(texture => texture.FxSampler).ToArray(),
			inputs, _states.Select(pair => new CFxPassState(pair.Key, null, pair.Value)).ToArray(), _problems);
	}

	private StringBuilder Stage(bool vertex, CFxFunction? entry, CFxShaderBinding? binding,
		Dictionary<string, CFxType> varyings, List<CShaderUniform> uniforms, List<CShaderTexture> textures)
	{
		_globals.Clear();
		_scopes.Clear();
		_locals = 0;
		var code = new StringBuilder("#version 430 core\n");
		code.Append(vertex ? Attributes : "layout(location=0) out vec4 color;").Append('\n');
		if (_spatialAdapter is { } adapter)
			code.Append(vertex ? adapter.VertexDeclarations : adapter.FragmentDeclarations).Append('\n');
		string direction = vertex ? "out " : "in ";
		foreach ((string semantic, CFxType type) in varyings)
		{
			if (type.Base != EFxBase.Float) code.Append("flat ");
			code.Append(direction).Append(GlslType(type)).Append(' ').Append(VaryingName(semantic)).Append(";\n");
		}
		if (Canvas)
		{
			code.Append(direction).Append("vec4 fx_modulate;\n");
			if (vertex) code.Append("uniform mat4 fx_canvas_transform = mat4(1.0);\n");
			else code.Append("uniform sampler2D fx_drawn;\n");
		}

		var reached = new HashSet<string>(StringComparer.Ordinal);
		var names = new HashSet<string>(StringComparer.Ordinal);
		if (entry is not null) Reach(entry, reached, names);
		if (binding is not null)
			foreach (var argument in binding.Arguments) Collect(argument, names);
		foreach (var variable in _effect.Variables.Reverse())
			if (names.Contains(variable.Name) && variable.Initialiser is { } initialiser) Collect(initialiser, names);

		foreach (CFxStruct type in StructsUsed(reached))
		{
			code.Append("struct ").Append(Rename(type.Name)).Append(" {\n");
			foreach (CFxField field in type.Fields)
			{
				code.Append('\t').Append(GlslType(field.Type)).Append(' ').Append(Rename(field.Name))
					.Append(field.ArraySize is { } size ? $"[{size}]" : "").Append(";\n");
			}
			code.Append("};\n\n");
		}

		WriteGlobals(code, names, uniforms, vertex);
		WriteSamplers(code, names, textures, vertex);
		code.Append(Helpers);
		if (!vertex) code.Append(ColourConversion).Append('\n');
		foreach (CFxFunction function in _effect.Functions)
		{
			if (reached.Contains(function.Name) && function == _effect.Function(function.Name))
			{
				WriteFunction(code, function);
			}
		}

		return code;
	}

	private readonly Dictionary<string, string> _states = new(StringComparer.Ordinal);

	private void SetStates(CFxPass pass)
	{
		if (_device is null)
		{
			_states["SRCBLEND"] = "SRCALPHA";
			_states["DESTBLEND"] = "INVSRCALPHA";
		}
		else
		{
			foreach ((string name, string value) in _device)
			{
				_states[name.ToUpperInvariant()] = Normalised(value);
			}
		}
		foreach (CFxPassState state in pass.States)
		{
			string key = state.Index is { } index ? $"{state.Name}[{index}]" : state.Name;
			_states[key] = Normalised(state.Value);
		}
		_states["ZENABLE"] = !Canvas && (_spatialAdapter?.ForceDepthTest == true || On("ZENABLE", true)) ? "1" : "0";
		_states["ZWRITEENABLE"] = !Canvas && On("ZWRITEENABLE", true) ? "1" : "0";
		_states["CULLMODE"] = "NONE";
		_states["ALPHATESTENABLE"] = On("ALPHATESTENABLE", false) ? "1" : "0";
		bool blend = On("ALPHABLENDENABLE", false);
		string source = State("SRCBLEND", "ONE");
		string destination = State("DESTBLEND", "ZERO");
		bool premultiply = blend && source == "SRCALPHA" && destination == "ZERO";
		if (premultiply) source = "ONE";
		_states["PREMULTIPLY"] = premultiply ? "1" : "0";
		_states["ALPHABLENDENABLE"] = blend && (source != "ONE" || destination != "ZERO") ? "1" : "0";
		_states["SRCBLEND"] = source;
		_states["DESTBLEND"] = destination;
	}

	private static string Normalised(string value)
	{
		string upper = value.Trim().ToUpperInvariant();
		foreach (string prefix in new[] { "D3DBLEND_", "D3DCMP_", "D3DCULL_", "D3DSTENCILOP_" })
		{
			if (upper.StartsWith(prefix, StringComparison.Ordinal))
			{
				return upper[prefix.Length..];
			}
		}
		return upper;
	}

	private string State(string name, string fallback) => _states.TryGetValue(name, out string? value) ? value : fallback;

	private bool On(string name, bool fallback)
	{
		string value = State(name, fallback ? "TRUE" : "FALSE");
		return value is "TRUE" or "1";
	}

	private string? AlphaTest()
	{
		if (!On("ALPHATESTENABLE", false))
		{
			return null;
		}
		string reference = State("ALPHAREF", "0");
		int value = reference.StartsWith("0X", StringComparison.Ordinal)
			? int.Parse(reference[2..], NumberStyles.HexNumber, CultureInfo.InvariantCulture)
			: int.TryParse(reference, NumberStyles.Integer, CultureInfo.InvariantCulture, out int parsed) ? parsed : 0;
		string limit = (value / 255.0).ToString("0.0########", CultureInfo.InvariantCulture);
		string? passes = State("ALPHAFUNC", "ALWAYS") switch
		{
			"ALWAYS" => null,
			"NEVER" => "false",
			"LESS" => $"fx_colour.a < {limit}",
			"LESSEQUAL" => $"fx_colour.a <= {limit}",
			"EQUAL" => $"fx_colour.a == {limit}",
			"GREATER" => $"fx_colour.a > {limit}",
			"NOTEQUAL" => $"fx_colour.a != {limit}",
			"GREATEREQUAL" => $"fx_colour.a >= {limit}",
			string other => Unknown(other),
		};
		return passes is null ? null : $"!({passes})";

		string? Unknown(string function)
		{
			Problem(0, $"the alpha test {function} is not known: not tested");
			return null;
		}
	}

	private void WriteColour(StringBuilder code)
	{
		if (AlphaTest() is { } discard)
			code.Append("\tif (").Append(discard).Append(") { discard; }\n");
		if (On("PREMULTIPLY", false)) code.Append("\tfx_colour.rgb *= fx_colour.a;\n");
		if (!On("ALPHABLENDENABLE", false) ||
			(_states["SRCBLEND"], _states["DESTBLEND"]) is ("ONE", "ONE") or ("DESTCOLOR", "ZERO") or ("ZERO", "SRCCOLOR"))
			code.Append("\tfx_colour.a = 1.0;\n");
		if (Canvas) code.Append("\tfx_colour = clamp(fx_colour, 0.0, 1.0) * fx_modulate;\n");
		code.Append("\tcolor = vec4(fx_to_linear(fx_colour.rgb), clamp(fx_colour.a, 0.0, 1.0));\n");
		if (_spatialAdapter is { OutputCode.Length: > 0 } adapter) code.Append(adapter.OutputCode).Append('\n');
	}

	internal const string ColourConversion = """
vec3 fx_to_linear(vec3 colour) {
    colour = clamp(colour, vec3(0.0), vec3(1.0));
    return mix(colour / 12.92, pow((colour + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), colour));
}
""";

	private const string Helpers = """
float fx_fmod(float dividend, float divisor) { return dividend - divisor * trunc(dividend / divisor); }
vec2 fx_fmod2(vec2 dividend, vec2 divisor) { return dividend - divisor * trunc(dividend / divisor); }
vec3 fx_fmod3(vec3 dividend, vec3 divisor) { return dividend - divisor * trunc(dividend / divisor); }
vec4 fx_fmod4(vec4 dividend, vec4 divisor) { return dividend - divisor * trunc(dividend / divisor); }

""";

	private void WriteGlobals(StringBuilder code, HashSet<string> names, List<CShaderUniform> uniforms, bool vertex)
	{
		foreach (CFxVariable variable in _effect.Variables)
		{
			if (variable.Type.Base is EFxBase.Texture or EFxBase.String)
			{
				continue;
			}
			string name = Rename(variable.Name);
			_globals[variable.Name] = new Symbol(variable.Type, variable.ArraySize, name);
			if (!names.Contains(variable.Name))
			{
				continue;
			}
			if (vertex && variable.IsParameter && _spatialAdapter?.VertexParameters?.TryGetValue(variable.Name, out var expression) == true)
			{
				_globals[variable.Name] = new Symbol(variable.Type, variable.ArraySize, expression);
				continue;
			}
			string array = variable.ArraySize is { } size ? $"[{size}]" : "";
			string type = GlslType(variable.Type);
			string? value = variable.Initialiser is { } initialiser ? Initialiser(initialiser, variable.Type, variable.ArraySize) : null;
			if (variable.IsParameter && variable.ArraySize is null && _shared?.TryGetValue(variable.Name, out string? shared) == true)
			{
				_globals[variable.Name] = new Symbol(variable.Type, null, shared);
				code.Append("uniform ").Append(type).Append(' ').Append(shared).Append(";\n");
				uniforms.Add(new CShaderUniform(variable.Name, shared, variable.Type, type, null, variable.Semantic,
					variable.Annotations, Shared: true));
			}
			else if (variable.IsParameter)
			{
				code.Append("uniform ").Append(type).Append(' ').Append(name).Append(array);
				if (value is not null && variable.ArraySize is null)
				{
					code.Append(" = ").Append(value);
				}
				code.Append(";\n");
				uniforms.Add(new CShaderUniform(variable.Name, name, variable.Type, type, variable.ArraySize, variable.Semantic,
					variable.Annotations));
			}
			else
			{
				if (value is null)
				{
					Problem(variable.Line, $"the constant '{variable.Name}' has no value");
					value = Zero(variable.Type);
				}
				code.Append("const ").Append(type).Append(' ').Append(name).Append(array).Append(" = ")
					.Append(variable.ArraySize is { } count ? $"{type}[{count}]({StripArray(value)})" : value).Append(";\n");
			}
		}
		code.Append('\n');
	}

	private static string StripArray(string value) => value.StartsWith('{') ? value[1..^1] : value;

	private void WriteSamplers(StringBuilder code, HashSet<string> names, List<CShaderTexture> textures, bool vertex)
	{
		HashSet<string> drawn = DrawnSamplers();
		foreach (CFxSampler sampler in _effect.Samplers)
		{
			bool isDrawn = drawn.Contains(sampler.Name);
			string name = isDrawn ? Drawn : Rename(sampler.Name);
			_globals[sampler.Name] = new Symbol(sampler.Type, null, name);
			if (!names.Contains(sampler.Name))
			{
				continue;
			}
			string State(string key, string fallback) => sampler.States.TryGetValue(key, out string? value) ? value.ToUpperInvariant() : fallback;
			bool linear = State("MINFILTER", "POINT") is "LINEAR" or "ANISOTROPIC" || State("MAGFILTER", "POINT") is "LINEAR" or "ANISOTROPIC";
			bool mipmap = State("MIPFILTER", "NONE") is not ("NONE" or "0");
			bool repeat = State("ADDRESSU", "WRAP") == "WRAP";
			string filter = (linear ? "filter_linear" : "filter_nearest") + (mipmap ? "_mipmap" : "");
			if (!isDrawn || vertex)
			{
				string type = sampler.Name == _spatialAdapter?.ArraySampler ? "sampler2DArray" : GlslType(sampler.Type);
				code.Append("uniform ").Append(type).Append(' ').Append(name).Append(";\n");
			}
			CFxVariable? texture = _effect.Variables.FirstOrDefault(candidate => candidate.Name == sampler.Texture);
			string? file = texture?.Annotations.TryGetValue("name", out string? named) == true ? named
				: texture?.Annotations.TryGetValue("ResourceName", out string? resource) == true ? resource : null;
			textures.Add(new CShaderTexture(sampler.Name, name, sampler.Texture, file, filter, repeat));
		}
		code.Append('\n');
	}

	private HashSet<string> DrawnSamplers()
	{
		return _drawnTexture is null ? new HashSet<string>()
			: _effect.Samplers.Where(candidate => string.Equals(candidate.Texture, _drawnTexture, StringComparison.Ordinal)).Select(candidate => candidate.Name).ToHashSet();
	}

	private void Reach(CFxFunction function, HashSet<string> reached, HashSet<string> names)
	{
		if (!reached.Add(function.Name))
		{
			return;
		}
		var found = new HashSet<string>(StringComparer.Ordinal);
		Collect(function.Body, found);
		foreach (string name in found)
		{
			names.Add(name);
			if (_effect.Function(name) is { } called && called != function)
			{
				Reach(called, reached, names);
			}
		}
	}

	private static void Collect(CFxStatement statement, HashSet<string> names)
	{
		switch (statement)
		{
			case CFxBlock block:
				foreach (CFxStatement inner in block.Statements)
				{
					Collect(inner, names);
				}
				break;
			case CFxDeclaration declaration:
				foreach (CFxDeclarator name in declaration.Names)
				{
					if (name.Initialiser is not null)
					{
						Collect(name.Initialiser, names);
					}
				}
				break;
			case CFxExpressionStatement expression:
				Collect(expression.Expression, names);
				break;
			case CFxReturn { Value: { } value }:
				Collect(value, names);
				break;
			case CFxIf branch:
				Collect(branch.Condition, names);
				Collect(branch.Then, names);
				if (branch.Else is not null)
				{
					Collect(branch.Else, names);
				}
				break;
			case CFxFor loop:
				if (loop.Initialiser is not null)
				{
					Collect(loop.Initialiser, names);
				}
				if (loop.Condition is not null)
				{
					Collect(loop.Condition, names);
				}
				if (loop.Step is not null)
				{
					Collect(loop.Step, names);
				}
				Collect(loop.Body, names);
				break;
		}
	}

	private static void Collect(CFxExpression expression, HashSet<string> names)
	{
		switch (expression)
		{
			case CFxName name:
				names.Add(name.Name);
				break;
			case CFxCall call:
				names.Add(call.Name);
				foreach (CFxExpression argument in call.Arguments)
				{
					Collect(argument, names);
				}
				break;
			case CFxUnary unary:
				Collect(unary.Operand, names);
				break;
			case CFxBinary binary:
				Collect(binary.Left, names);
				Collect(binary.Right, names);
				break;
			case CFxConditional conditional:
				Collect(conditional.Condition, names);
				Collect(conditional.WhenTrue, names);
				Collect(conditional.WhenFalse, names);
				break;
			case CFxMember member:
				Collect(member.Target, names);
				break;
			case CFxIndex index:
				Collect(index.Target, names);
				Collect(index.Index, names);
				break;
			case CFxCast cast:
				Collect(cast.Operand, names);
				break;
			case CFxAssign assign:
				Collect(assign.Target, names);
				Collect(assign.Value, names);
				break;
			case CFxInitialiserList list:
				foreach (CFxExpression item in list.Items)
				{
					Collect(item, names);
				}
				break;
		}
	}

	private IEnumerable<CFxStruct> StructsUsed(HashSet<string> reached)
	{
		var used = new HashSet<string>(StringComparer.Ordinal);
		void Use(CFxType type)
		{
			if (type.Base == EFxBase.Struct && type.Name is { } name && used.Add(name) && _effect.Struct(name) is { } found)
			{
				foreach (CFxField field in found.Fields)
				{
					Use(field.Type);
				}
			}
		}
		foreach (CFxFunction function in _effect.Functions.Where(candidate => reached.Contains(candidate.Name)))
		{
			Use(function.ReturnType);
			foreach (CFxParameter parameter in function.Parameters)
			{
				Use(parameter.Type);
			}
			UseIn(function.Body, Use);
		}
		return _effect.Structs.Where(candidate => used.Contains(candidate.Name));
	}

	private static void UseIn(CFxStatement statement, Action<CFxType> use)
	{
		switch (statement)
		{
			case CFxBlock block:
				foreach (CFxStatement inner in block.Statements)
				{
					UseIn(inner, use);
				}
				break;
			case CFxDeclaration declaration:
				use(declaration.Type);
				break;
			case CFxIf branch:
				UseIn(branch.Then, use);
				if (branch.Else is not null)
				{
					UseIn(branch.Else, use);
				}
				break;
			case CFxFor loop:
				if (loop.Initialiser is not null)
				{
					UseIn(loop.Initialiser, use);
				}
				UseIn(loop.Body, use);
				break;
		}
	}

	private int _locals;

	private string LocalName(string name)
	{
		string renamed = Rename(name);
		bool hides = Lookup(name) is not null || _effect.Function(name) is not null || _effect.Struct(name) is not null;
		return hides ? $"fx_{++_locals}_{name}" : renamed;
	}

	private void WriteFunction(StringBuilder code, CFxFunction function)
	{
		_function = function;
		_scopes = new Stack<Dictionary<string, Symbol>>();
		var scope = new Dictionary<string, Symbol>(StringComparer.Ordinal);
		_scopes.Push(scope);
		code.Append(GlslType(function.ReturnType)).Append(' ').Append(Rename(function.Name)).Append('(');
		var parameters = new List<string>();
		foreach (CFxParameter parameter in function.Parameters)
		{
			string modifier = parameter.Modifier is "out" or "inout" ? parameter.Modifier + " " : "";
			string name = LocalName(parameter.Name);
			scope[parameter.Name] = new Symbol(parameter.Type, parameter.ArraySize, name);
			parameters.Add($"{modifier}{GlslType(parameter.Type)} {name}{(parameter.ArraySize is { } size ? $"[{size}]" : "")}");
		}
		code.Append(string.Join(", ", parameters)).Append(") ");
		WriteBlock(code, function.Body, 0);
		code.Append("\n\n");
		_function = null;
	}

	private void WriteBlock(StringBuilder code, CFxBlock block, int depth)
	{
		_scopes.Push(new Dictionary<string, Symbol>(StringComparer.Ordinal));
		code.Append("{\n");
		foreach (CFxStatement statement in block.Statements)
		{
			WriteStatement(code, statement, depth + 1);
		}
		code.Append(new string('\t', depth)).Append('}');
		_scopes.Pop();
	}

	private void WriteStatement(StringBuilder code, CFxStatement statement, int depth)
	{
		string indent = new('\t', depth);
		switch (statement)
		{
			case CFxBlock block:
				code.Append(indent);
				WriteBlock(code, block, depth);
				code.Append('\n');
				break;
			case CFxDeclaration declaration:
				foreach (CFxDeclarator name in declaration.Names)
				{
					string renamed = LocalName(name.Name);
					string type = GlslType(declaration.Type);
					code.Append(indent).Append(declaration.IsConst ? "const " : "").Append(type).Append(' ').Append(renamed)
						.Append(name.ArraySize is { } size ? $"[{size}]" : "");
					if (name.Initialiser is { } given)
					{
						string value = Initialiser(given, declaration.Type, name.ArraySize);
						code.Append(" = ").Append(name.ArraySize is { } count ? $"{type}[{count}]({StripArray(value)})" : value);
					}
					else if (declaration.IsConst)
					{
						Problem(declaration.Line, $"the constant '{name.Name}' has no value");
					}
					code.Append(";\n");
					_scopes.Peek()[name.Name] = new Symbol(declaration.Type, name.ArraySize, renamed);
				}
				break;
			case CFxExpressionStatement expression:
				code.Append(indent).Append(StatementExpression(expression.Expression)).Append(";\n");
				break;
			case CFxReturn ret:
				if (ret.Value is null)
				{
					code.Append(indent).Append("return;\n");
				}
				else
				{
					CFxType returnType = _function?.ReturnType ?? CFxType.Void;
					code.Append(indent).Append("return ").Append(Convert(Expression(ret.Value), returnType, ret.Line)).Append(";\n");
				}
				break;
			case CFxIf branch:
				code.Append(indent).Append("if (").Append(Condition(branch.Condition)).Append(") ");
				WriteBody(code, branch.Then, depth);
				if (branch.Else is not null)
				{
					code.Append(" else ");
					WriteBody(code, branch.Else, depth);
				}
				code.Append('\n');
				break;
			case CFxFor loop:
				_scopes.Push(new Dictionary<string, Symbol>(StringComparer.Ordinal));
				string initialiser = "";
				if (loop.Initialiser is not null)
				{
					var inner = new StringBuilder();
					WriteStatement(inner, loop.Initialiser, 0);
					initialiser = inner.ToString().TrimEnd('\n', ';');
				}
				code.Append(indent).Append("for (").Append(initialiser).Append("; ")
					.Append(loop.Condition is null ? "" : Condition(loop.Condition)).Append("; ")
					.Append(loop.Step is null ? "" : StatementExpression(loop.Step)).Append(") ");
				WriteBody(code, loop.Body, depth);
				code.Append('\n');
				_scopes.Pop();
				break;
			case CFxJump jump:
				code.Append(indent).Append(jump.Keyword).Append(";\n");
				break;
		}
	}

	private void WriteBody(StringBuilder code, CFxStatement body, int depth)
	{
		CFxBlock block = body as CFxBlock ?? new CFxBlock(body.Line, new[] { body });
		WriteBlock(code, block, depth);
	}

	private string StatementExpression(CFxExpression expression)
	{
		if (expression is CFxCall { Name: "clip" } clip && clip.Arguments.Count == 1)
		{
			Typed value = Expression(clip.Arguments[0]);
			return value.Type.IsScalar
				? $"if ({Convert(value, CFxType.Float, clip.Line)} < 0.0) {{ discard; }}"
				: $"if (any(lessThan({value.Code}, {GlslType(value.Type.WithBase(EFxBase.Float))}(0.0)))) {{ discard; }}";
		}
		if (expression is CFxCall { Name: "sincos" } sincos && sincos.Arguments.Count == 3)
		{
			Typed angle = Expression(sincos.Arguments[0]);
			Typed sine = Expression(sincos.Arguments[1]);
			Typed cosine = Expression(sincos.Arguments[2]);
			return $"{sine.Code} = {Convert(new Typed($"sin({angle.Code})", angle.Type), sine.Type, sincos.Line)}; " +
				$"{cosine.Code} = {Convert(new Typed($"cos({angle.Code})", angle.Type), cosine.Type, sincos.Line)}";
		}
		return Expression(expression).Code;
	}

	private string Condition(CFxExpression expression)
	{
		Typed value = Expression(expression);
		if (value.Type.Base == EFxBase.Bool && value.Type.IsScalar)
		{
			return Strip(value.Code);
		}
		if (!value.Type.IsScalar)
		{
			Problem(expression.Line, $"a condition of type {value.Type}: its first component is tested");
		}
		Typed first = new(Convert(value, value.Type.IsScalar ? value.Type : CFxType.Vector(value.Type.Base, 1), expression.Line),
			CFxType.Vector(value.Type.Base, 1));
		return first.Type.Base == EFxBase.Int ? $"{first.Code} != 0" : $"{first.Code} != 0.0";
	}

	private static string Strip(string code)
	{
		if (code.Length < 2 || code[0] != '(' || code[^1] != ')')
		{
			return code;
		}
		int depth = 0;
		for (int cursor = 0; cursor < code.Length - 1; cursor++)
		{
			depth += code[cursor] == '(' ? 1 : code[cursor] == ')' ? -1 : 0;
			if (depth == 0)
			{
				return code;
			}
		}
		return code[1..^1];
	}

	private Symbol? Lookup(string name)
	{
		foreach (Dictionary<string, Symbol> scope in _scopes)
		{
			if (scope.TryGetValue(name, out Symbol symbol))
			{
				return symbol;
			}
		}
		return _globals.TryGetValue(name, out Symbol global) ? global : null;
	}

	private Typed Expression(CFxExpression expression)
	{
		switch (expression)
		{
			case CFxLiteral literal:
				return Literal(literal);
			case CFxName name:
				if (Lookup(name.Name) is { } symbol)
				{
					return new Typed(symbol.Code, symbol.Type, symbol.ArraySize);
				}
				Problem(name.Line, $"'{name.Name}' is not declared");
				return new Typed(Rename(name.Name), CFxType.Float);
			case CFxUnary unary:
				return Unary(unary);
			case CFxBinary binary:
				return Binary(binary);
			case CFxConditional conditional:
				return Conditional(conditional);
			case CFxCall call:
				return Call(call);
			case CFxMember member:
				return Member(member);
			case CFxIndex index:
				return Index(index);
			case CFxCast cast:
				return Cast(cast);
			case CFxAssign assign:
				return Assign(assign);
			case CFxInitialiserList list:
				Problem(list.Line, "a list of values where no type says what it makes");
				return new Typed("0.0", CFxType.Float);
			default:
				Problem(expression.Line, $"an expression not translated: {expression.GetType().Name}");
				return new Typed("0.0", CFxType.Float);
		}
	}

	private static Typed Literal(CFxLiteral literal)
	{
		string text = literal.Text;
		if (text is "true" or "false")
		{
			return new Typed(text, CFxType.Bool);
		}
		string trimmed = text.TrimEnd('f', 'F', 'h', 'H', 'u', 'U', 'l', 'L');
		bool isFloat = text.Length != trimmed.Length && text[^1] is 'f' or 'F' or 'h' or 'H'
			|| trimmed.Contains('.') || (!trimmed.StartsWith("0x", StringComparison.OrdinalIgnoreCase) && trimmed.Contains('e', StringComparison.OrdinalIgnoreCase));
		if (!isFloat)
		{
			if (trimmed.StartsWith("0x", StringComparison.OrdinalIgnoreCase))
			{
				trimmed = long.Parse(trimmed[2..], NumberStyles.HexNumber, CultureInfo.InvariantCulture).ToString(CultureInfo.InvariantCulture);
			}
			return new Typed(trimmed, CFxType.Int);
		}
		return new Typed(FloatText(trimmed), CFxType.Float);
	}

	private static string FloatText(string text)
	{
		if (text.StartsWith('.'))
		{
			text = "0" + text;
		}
		int exponent = text.IndexOfAny(new[] { 'e', 'E' });
		string mantissa = exponent < 0 ? text : text[..exponent];
		string rest = exponent < 0 ? "" : text[exponent..];
		if (!mantissa.Contains('.'))
		{
			mantissa += ".0";
		}
		else if (mantissa.EndsWith('.'))
		{
			mantissa += "0";
		}
		return mantissa + rest;
	}

	private Typed Unary(CFxUnary unary)
	{
		Typed operand = Expression(unary.Operand);
		switch (unary.Operator)
		{
			case "-":
				return new Typed($"(-{operand.Code})", operand.Type.Base == EFxBase.Bool ? operand.Type.WithBase(EFxBase.Int) : operand.Type);
			case "+":
				return operand;
			case "!":
				if (operand.Type.IsScalar)
				{
					return new Typed($"(!{BoolOf(operand, unary.Line)})", CFxType.Bool);
				}
				CFxType bools = operand.Type.WithBase(EFxBase.Bool);
				return new Typed($"not({Convert(operand, bools, unary.Line)})", bools);
			case "~":
				return new Typed($"(~{operand.Code})", operand.Type);
			default:
				return new Typed(unary.Postfix ? $"{operand.Code}{unary.Operator}" : $"{unary.Operator}{operand.Code}", operand.Type);
		}
	}

	private string BoolOf(Typed value, int line)
	{
		return value.Type.Base == EFxBase.Bool ? value.Code : Convert(value, CFxType.Bool, line);
	}

	private Typed Binary(CFxBinary binary)
	{
		Typed left = Expression(binary.Left);
		Typed right = Expression(binary.Right);
		string op = binary.Operator;
		if (op is "&&" or "||")
		{
			if (!left.Type.IsScalar || !right.Type.IsScalar)
			{
				Problem(binary.Line, $"'{op}' between vectors");
			}
			return new Typed($"({BoolOf(left, binary.Line)} {op} {BoolOf(right, binary.Line)})", CFxType.Bool);
		}
		if (left.Type.IsMatrix || right.Type.IsMatrix)
		{
			return MatrixArithmetic(binary, left, right);
		}
		CFxType common = Common(left.Type, right.Type, op is "+" or "-" or "*" or "/" or "%");
		string lhs = Convert(left, left.Type.IsScalar && !common.IsScalar ? CFxType.Vector(common.Base, 1) : common, binary.Line);
		string rhs = Convert(right, right.Type.IsScalar && !common.IsScalar ? CFxType.Vector(common.Base, 1) : common, binary.Line);
		switch (op)
		{
			case "<" or ">" or "<=" or ">=" or "==" or "!=":
				if (common.IsScalar)
				{
					return new Typed($"({lhs} {op} {rhs})", CFxType.Bool);
				}
				lhs = Convert(left, common, binary.Line);
				rhs = Convert(right, common, binary.Line);
				string function = op switch
				{
					"<" => "lessThan",
					">" => "greaterThan",
					"<=" => "lessThanEqual",
					">=" => "greaterThanEqual",
					"==" => "equal",
					_ => "notEqual",
				};
				return new Typed($"{function}({lhs}, {rhs})", common.WithBase(EFxBase.Bool));
			case "%":
				if (common.Base == EFxBase.Float)
				{
					lhs = Convert(left, common, binary.Line);
					rhs = Convert(right, common, binary.Line);
					return new Typed(common.IsScalar ? $"fx_fmod({lhs}, {rhs})" : $"fx_fmod{common.Columns}({lhs}, {rhs})", common);
				}
				return new Typed($"({lhs} % {rhs})", common);
			default:
				return new Typed($"({lhs} {op} {rhs})", common);
		}
	}

	private Typed MatrixArithmetic(CFxBinary binary, Typed left, Typed right)
	{
		if (left.Type.IsMatrix && right.Type.IsMatrix)
		{
			if (left.Type.Rows != right.Type.Rows || left.Type.Columns != right.Type.Columns)
			{
				Problem(binary.Line, $"'{binary.Operator}' between a {left.Type} and a {right.Type}");
			}
			return binary.Operator == "*"
				? new Typed($"matrixCompMult({left.Code}, {right.Code})", left.Type)
				: new Typed($"({left.Code} {binary.Operator} {right.Code})", left.Type);
		}
		Typed matrix = left.Type.IsMatrix ? left : right;
		Typed other = left.Type.IsMatrix ? right : left;
		if (!other.Type.IsScalar)
		{
			Problem(binary.Line, $"'{binary.Operator}' between a matrix and a {other.Type}, which HLSL does component by component");
		}
		string scalar = Convert(other, CFxType.Float, binary.Line);
		return left.Type.IsMatrix
			? new Typed($"({matrix.Code} {binary.Operator} {scalar})", matrix.Type)
			: new Typed($"({scalar} {binary.Operator} {matrix.Code})", matrix.Type);
	}

	private static CFxType Common(CFxType lhs, CFxType rhs, bool arithmetic)
	{
		EFxBase scalar = lhs.Base == EFxBase.Float || rhs.Base == EFxBase.Float ? EFxBase.Float
			: lhs.Base == EFxBase.Int || rhs.Base == EFxBase.Int ? EFxBase.Int
			: arithmetic ? EFxBase.Int : EFxBase.Bool;
		int size = lhs.IsScalar ? rhs.Columns : rhs.IsScalar ? lhs.Columns : Math.Min(lhs.Columns, rhs.Columns);
		return CFxType.Vector(scalar, size);
	}

	private Typed Conditional(CFxConditional conditional)
	{
		Typed condition = Expression(conditional.Condition);
		Typed whenTrue = Expression(conditional.WhenTrue);
		Typed whenFalse = Expression(conditional.WhenFalse);
		CFxType common = whenTrue.Type.IsNumeric && whenFalse.Type.IsNumeric
			? Common(whenTrue.Type, whenFalse.Type, false)
			: whenTrue.Type;
		string lhs = Convert(whenTrue, common, conditional.Line);
		string rhs = Convert(whenFalse, common, conditional.Line);
		if (!condition.Type.IsScalar)
		{
			CFxType bools = CFxType.Vector(EFxBase.Bool, common.Columns);
			return new Typed($"mix({rhs}, {lhs}, {Convert(condition, bools, conditional.Line)})", common);
		}
		return new Typed($"({BoolOf(condition, conditional.Line)} ? {lhs} : {rhs})", common);
	}

	private Typed Member(CFxMember member)
	{
		Typed target = Expression(member.Target);
		if (target.Type.Base == EFxBase.Struct)
		{
			CFxField? field = _effect.Struct(target.Type.Name!)?.Fields.FirstOrDefault(candidate => candidate.Name == member.Member);
			if (field is null)
			{
				Problem(member.Line, $"'{target.Type.Name}' has no field '{member.Member}'");
				return new Typed($"{target.Code}.{Rename(member.Member)}", CFxType.Float);
			}
			return new Typed($"{target.Code}.{Rename(member.Member)}", field.Type, field.ArraySize);
		}
		if (target.Type.IsNumeric && !target.Type.IsMatrix && Swizzle.IsMatch(member.Member))
		{
			int length = member.Member.Length;
			CFxType type = CFxType.Vector(target.Type.Base, length);
			if (target.Type.IsScalar)
			{
				if (member.Member.Any(component => component is not ('x' or 'r')))
				{
					Problem(member.Line, $"a scalar has no component '{member.Member}'");
				}
				return length == 1 ? target : new Typed($"{GlslType(type)}({target.Code})", type);
			}
			return new Typed($"{Parenthesised(target.Code)}.{member.Member}", type);
		}
		Problem(member.Line, $"'.{member.Member}' on a {target.Type}");
		return new Typed($"{target.Code}.{member.Member}", CFxType.Float);
	}

	private Typed Index(CFxIndex index)
	{
		Typed target = Expression(index.Target);
		Typed position = Expression(index.Index);
		string at = Convert(position, CFxType.Int, index.Line);
		if (target.ArraySize is not null)
		{
			return new Typed($"{target.Code}[{at}]", target.Type);
		}
		if (target.Type.IsMatrix)
		{
			int padded = Math.Max(target.Type.Rows, target.Type.Columns);
			CFxType row = CFxType.Vector(target.Type.Base, target.Type.Columns);
			string code = $"{target.Code}[{at}]";
			return new Typed(padded == target.Type.Columns ? code : $"{code}.{"xyzw"[..target.Type.Columns]}", row);
		}
		if (target.Type.IsVector)
		{
			return new Typed($"{target.Code}[{at}]", CFxType.Vector(target.Type.Base, 1));
		}
		Problem(index.Line, $"an index into a {target.Type}");
		return target;
	}

	private Typed Cast(CFxCast cast)
	{
		if (cast.Type.Base == EFxBase.Struct)
		{
			if (cast.Operand is CFxLiteral { Text: "0" or "0.0" or "0.0f" or "0.f" })
			{
				return new Typed(Zero(cast.Type), cast.Type);
			}
			Problem(cast.Line, $"a cast to the struct '{cast.Type.Name}' of anything but nought");
			return new Typed(Zero(cast.Type), cast.Type);
		}
		Typed operand = Expression(cast.Operand);
		return new Typed(Convert(operand, cast.Type, cast.Line), cast.Type);
	}

	private Typed Assign(CFxAssign assign)
	{
		Typed target = Expression(assign.Target);
		Typed value = Expression(assign.Value);
		if (assign.Operator == "=")
		{
			return new Typed($"{target.Code} = {Convert(value, target.Type, assign.Line)}", target.Type);
		}
		string op = assign.Operator[..1];
		if (target.Type.IsMatrix || value.Type.IsMatrix)
		{
			if (op == "*" && target.Type.IsMatrix && value.Type.IsMatrix)
			{
				return new Typed($"{target.Code} = matrixCompMult({target.Code}, {value.Code})", target.Type);
			}
			return new Typed($"{target.Code} {assign.Operator} {Convert(value, value.Type.IsScalar ? CFxType.Float : target.Type, assign.Line)}", target.Type);
		}
		CFxType right = value.Type.IsScalar ? CFxType.Vector(target.Type.Base, 1) : target.Type;
		string converted = Convert(value, right, assign.Line);
		if (op == "%" && target.Type.Base == EFxBase.Float)
		{
			string helper = target.Type.IsScalar ? "fx_fmod" : $"fx_fmod{target.Type.Columns}";
			return new Typed($"{target.Code} = {helper}({target.Code}, {Convert(value, target.Type, assign.Line)})", target.Type);
		}
		return new Typed($"{target.Code} {assign.Operator} {converted}", target.Type);
	}

	private string Initialiser(CFxExpression initialiser, CFxType type, int? arraySize)
	{
		if (initialiser is not CFxInitialiserList list)
		{
			return Convert(Expression(initialiser), type, initialiser.Line);
		}
		if (arraySize is not null)
		{
			return "{" + string.Join(", ", list.Items.Select(item => Initialiser(item, type, null))) + "}";
		}
		if (type.Base == EFxBase.Struct)
		{
			CFxStruct? found = _effect.Struct(type.Name!);
			if (found is null || found.Fields.Count != list.Items.Count)
			{
				Problem(list.Line, $"a list of {list.Items.Count} values for the struct '{type.Name}'");
				return Zero(type);
			}
			return $"{Rename(type.Name!)}({string.Join(", ", list.Items.Select((item, cursor) => Initialiser(item, found.Fields[cursor].Type, found.Fields[cursor].ArraySize)))})";
		}
		var scalars = new List<string>();
		foreach (CFxExpression item in list.Items)
		{
			Typed value = Expression(item);
			scalars.Add(value.Type.IsScalar ? Convert(value, CFxType.Vector(type.Base, 1), item.Line)
				: Convert(value, value.Type.WithBase(type.Base), item.Line));
		}
		return $"{GlslType(type)}({string.Join(", ", scalars)})";
	}

	private Typed Call(CFxCall call)
	{
		if (CFxType.FromName(call.Name) is { IsNumeric: true } constructed)
		{
			return Construct(call, constructed);
		}
		if (_effect.Function(call.Name) is { } function)
		{
			return UserCall(call, function);
		}
		var arguments = call.Arguments.Select(Expression).ToList();
		return Intrinsic(call, arguments);
	}

	private Typed Construct(CFxCall call, CFxType type)
	{
		var arguments = call.Arguments.Select(Expression).ToList();
		if (type.IsScalar)
		{
			return arguments.Count == 1 ? new Typed(Convert(arguments[0], type, call.Line), type)
				: new Typed($"{GlslType(type)}({string.Join(", ", arguments.Select(part => part.Code))})", type);
		}
		if (type.IsMatrix && type.Rows != type.Columns)
		{
			Problem(call.Line, $"a {type} built from its components");
		}
		var parts = arguments.Select(argument => argument.Type.IsScalar
			? Convert(argument, CFxType.Vector(type.Base, 1), call.Line)
			: Convert(argument, argument.Type.WithBase(type.Base), call.Line));
		if (arguments.Count == 1 && arguments[0].Type.IsScalar && type.IsMatrix)
		{
			Problem(call.Line, $"a {type} made of one value, which GLSL puts on the diagonal alone");
		}
		return new Typed($"{GlslType(type)}({string.Join(", ", parts)})", type);
	}

	private Typed UserCall(CFxCall call, CFxFunction function)
	{
		if (call.Arguments.Count != function.Parameters.Count)
		{
			Problem(call.Line, $"'{call.Name}' given {call.Arguments.Count} arguments for {function.Parameters.Count}");
		}
		var arguments = new List<string>();
		for (int cursor = 0; cursor < call.Arguments.Count; cursor++)
		{
			Typed argument = Expression(call.Arguments[cursor]);
			if (cursor >= function.Parameters.Count)
			{
				arguments.Add(argument.Code);
				continue;
			}
			CFxParameter parameter = function.Parameters[cursor];
			if (parameter.Modifier is "out" or "inout")
			{
				if (!SameType(argument.Type, parameter.Type))
				{
					Problem(call.Line, $"'{call.Name}' writes a {parameter.Type} into a {argument.Type}");
				}
				arguments.Add(argument.Code);
			}
			else
			{
				arguments.Add(Convert(argument, parameter.Type, call.Line));
			}
		}
		return new Typed($"{Rename(function.Name)}({string.Join(", ", arguments)})", function.ReturnType);
	}

	private Typed Intrinsic(CFxCall call, List<Typed> args)
	{
		string name = call.Name;
		int line = call.Line;
		Typed Fail(string message)
		{
			Problem(line, message);
			return new Typed("0.0", CFxType.Float);
		}
		bool Count(int expected)
		{
			if (args.Count == expected)
			{
				return true;
			}
			Problem(line, $"'{name}' given {args.Count} arguments for {expected}");
			return false;
		}
		CFxType FloatOf(CFxType type) => type.IsMatrix ? type.WithBase(EFxBase.Float) : CFxType.Vector(EFxBase.Float, type.Columns);
		CFxType Same(IEnumerable<Typed> values)
		{
			var list = values.ToList();
			int size = list.Where(candidate => !candidate.Type.IsScalar).Select(candidate => candidate.Type.Columns).DefaultIfEmpty(1).Min();
			return CFxType.Vector(EFxBase.Float, size);
		}
		string As(Typed value, CFxType type) => Convert(value, type, line);
		switch (name)
		{
			case "mul":
				return Count(2) ? Multiply(args[0], args[1], line) : Fail("mul");
			case "tex2D" or "tex1D":
				if (args.Count == 4)
				{
					return new Typed($"textureGrad({args[0].Code}, {As(args[1], CFxType.Vector(EFxBase.Float, 2))}, " +
						$"{As(args[2], CFxType.Vector(EFxBase.Float, 2))}, {As(args[3], CFxType.Vector(EFxBase.Float, 2))})",
						CFxType.Vector(EFxBase.Float, 4));
				}
				if (!Count(2)) return Fail(name);
				string coordinate = TextureCoordinate(args[1], name == "tex1D", line);
				if (_spatialAdapter is { ArraySampler: { } sampler, ArrayCoordinates: { } project } && args[0].Code == Rename(sampler))
					coordinate = $"{project}({args[0].Code}, {coordinate})";
				return new Typed($"texture({args[0].Code}, {coordinate})", CFxType.Vector(EFxBase.Float, 4));
			case "tex2Dlod":
				return Count(2) ? new Typed($"textureLod({args[0].Code}, {Parenthesised(As(args[1], CFxType.Vector(EFxBase.Float, 4)))}.xy, " +
					$"{Parenthesised(As(args[1], CFxType.Vector(EFxBase.Float, 4)))}.w)", CFxType.Vector(EFxBase.Float, 4)) : Fail(name);
			case "tex2Dbias":
				return Count(2) ? new Typed($"texture({args[0].Code}, {Parenthesised(As(args[1], CFxType.Vector(EFxBase.Float, 4)))}.xy, " +
					$"{Parenthesised(As(args[1], CFxType.Vector(EFxBase.Float, 4)))}.w)", CFxType.Vector(EFxBase.Float, 4)) : Fail(name);
			case "tex2Dproj":
				return Count(2) ? new Typed($"textureProj({args[0].Code}, {As(args[1], CFxType.Vector(EFxBase.Float, 4))})",
					CFxType.Vector(EFxBase.Float, 4)) : Fail(name);
			case "texCUBE":
				return Count(2) ? new Typed($"texture({args[0].Code}, {As(args[1], CFxType.Vector(EFxBase.Float, 3))})",
					CFxType.Vector(EFxBase.Float, 4)) : Fail(name);
			case "lerp":
			{
				if (!Count(3))
				{
					return Fail(name);
				}
				CFxType type = Same(args.Take(2));
				CFxType weight = args[2].Type.IsScalar ? CFxType.Float : type;
				return new Typed($"mix({As(args[0], type)}, {As(args[1], type)}, {As(args[2], weight)})", type);
			}
			case "saturate":
			{
				if (!Count(1))
				{
					return Fail(name);
				}
				CFxType type = FloatOf(args[0].Type);
				return new Typed($"clamp({As(args[0], type)}, 0.0, 1.0)", type);
			}
			case "clamp":
			{
				if (!Count(3))
				{
					return Fail(name);
				}
				CFxType type = Same(args);
				CFxType bound = args[1].Type.IsScalar && args[2].Type.IsScalar ? CFxType.Float : type;
				return new Typed($"clamp({As(args[0], type)}, {As(args[1], bound)}, {As(args[2], bound)})", type);
			}
			case "min" or "max" or "pow" or "atan2" or "fmod" or "step" or "reflect" or "distance":
			{
				if (!Count(2))
				{
					return Fail(name);
				}
				CFxType type = Same(args);
				string lhs = As(args[0], type);
				string rhs = As(args[1], type);
				return name switch
				{
					"atan2" => new Typed($"atan({lhs}, {rhs})", type),
					"fmod" => new Typed(type.IsScalar ? $"fx_fmod({lhs}, {rhs})" : $"fx_fmod{type.Columns}({lhs}, {rhs})", type),
					"distance" => new Typed($"distance({lhs}, {rhs})", CFxType.Float),
					_ => new Typed($"{name}({lhs}, {rhs})", type),
				};
			}
			case "smoothstep":
			{
				if (!Count(3))
				{
					return Fail(name);
				}
				CFxType type = Same(args);
				return new Typed($"smoothstep({As(args[0], type)}, {As(args[1], type)}, {As(args[2], type)})", type);
			}
			case "dot":
			{
				if (!Count(2))
				{
					return Fail(name);
				}
				CFxType type = Same(args);
				return new Typed(type.IsScalar ? $"({As(args[0], type)} * {As(args[1], type)})" : $"dot({As(args[0], type)}, {As(args[1], type)})",
					CFxType.Float);
			}
			case "cross":
				return Count(2) ? new Typed($"cross({As(args[0], CFxType.Vector(EFxBase.Float, 3))}, {As(args[1], CFxType.Vector(EFxBase.Float, 3))})",
					CFxType.Vector(EFxBase.Float, 3)) : Fail(name);
			case "length":
				return Count(1) ? new Typed($"length({As(args[0], FloatOf(args[0].Type))})", CFxType.Float) : Fail(name);
			case "refract":
			{
				if (!Count(3))
				{
					return Fail(name);
				}
				CFxType type = Same(args.Take(2));
				return new Typed($"refract({As(args[0], type)}, {As(args[1], type)}, {As(args[2], CFxType.Float)})", type);
			}
			case "any" or "all":
			{
				if (!Count(1))
				{
					return Fail(name);
				}
				if (args[0].Type.IsScalar)
				{
					return new Typed(BoolOf(args[0], line), CFxType.Bool);
				}
				CFxType bools = args[0].Type.WithBase(EFxBase.Bool);
				return new Typed($"{name}({As(args[0], bools)})", CFxType.Bool);
			}
			case "transpose":
				return Count(1) ? new Typed($"transpose({args[0].Code})",
					CFxType.Matrix(args[0].Type.Base, args[0].Type.Columns, args[0].Type.Rows)) : Fail(name);
			case "determinant":
				return Count(1) ? new Typed($"determinant({args[0].Code})", CFxType.Float) : Fail(name);
			case "log10":
			{
				if (!Count(1))
				{
					return Fail(name);
				}
				CFxType type = FloatOf(args[0].Type);
				return new Typed($"(log({As(args[0], type)}) / log(10.0))", type);
			}
			case "rcp":
			{
				if (!Count(1))
				{
					return Fail(name);
				}
				CFxType type = FloatOf(args[0].Type);
				return new Typed($"(1.0 / {Parenthesised(As(args[0], type))})", type);
			}
		}
		string? unary = name switch
		{
			"frac" => "fract",
			"rsqrt" => "inversesqrt",
			"ddx" => "dFdx",
			"ddy" => "dFdy",
			"fwidth" => "fwidth",
			"normalize" or "abs" or "sign" or "floor" or "ceil" or "round" or "trunc" or "sqrt" or "exp" or "exp2" or "log"
				or "log2" or "sin" or "cos" or "tan" or "asin" or "acos" or "atan" or "sinh" or "cosh" or "tanh"
				or "radians" or "degrees" => name,
			_ => null,
		};
		if (unary is not null)
		{
			if (!Count(1))
			{
				return Fail(name);
			}
			CFxType type = args[0].Type.Base == EFxBase.Int && name is "abs" or "sign" ? args[0].Type : FloatOf(args[0].Type);
			return new Typed($"{unary}({As(args[0], type)})", type);
		}
		return Fail($"the function '{name}' is not translated");
	}

	private string TextureCoordinate(Typed coordinate, bool oneDimensional, int line)
	{
		if (oneDimensional)
		{
			return $"vec2({Convert(coordinate, CFxType.Float, line)}, 0.5)";
		}
		return Convert(coordinate, CFxType.Vector(EFxBase.Float, 2), line);
	}

	private Typed Multiply(Typed lhs, Typed rhs, int line)
	{
		if (lhs.Type.IsScalar || rhs.Type.IsScalar)
		{
			CFxType type = lhs.Type.IsScalar ? rhs.Type : lhs.Type;
			if (type.IsMatrix)
			{
				return new Typed($"({Convert(lhs.Type.IsScalar ? lhs : rhs, CFxType.Float, line)} * {(lhs.Type.IsScalar ? rhs : lhs).Code})", type);
			}
			CFxType common = Common(lhs.Type, rhs.Type, true);
			return new Typed($"({Convert(lhs, lhs.Type.IsScalar ? CFxType.Vector(common.Base, 1) : common, line)} * " +
				$"{Convert(rhs, rhs.Type.IsScalar ? CFxType.Vector(common.Base, 1) : common, line)})", common);
		}
		if (lhs.Type.IsVector && rhs.Type.IsVector)
		{
			CFxType common = Common(lhs.Type, rhs.Type, true).WithBase(EFxBase.Float);
			return new Typed($"dot({Convert(lhs, common, line)}, {Convert(rhs, common, line)})", CFxType.Float);
		}
		if (lhs.Type.IsVector && rhs.Type.IsMatrix)
		{
			int padded = Math.Max(rhs.Type.Rows, rhs.Type.Columns);
			string vector = Pad(Convert(lhs, CFxType.Vector(EFxBase.Float, Math.Min(lhs.Type.Columns, rhs.Type.Rows)), line),
				Math.Min(lhs.Type.Columns, rhs.Type.Rows), padded);
			return new Typed(Cut($"({rhs.Code} * {vector})", padded, rhs.Type.Columns), CFxType.Vector(EFxBase.Float, rhs.Type.Columns));
		}
		if (lhs.Type.IsMatrix && rhs.Type.IsVector)
		{
			int padded = Math.Max(lhs.Type.Rows, lhs.Type.Columns);
			string vector = Pad(Convert(rhs, CFxType.Vector(EFxBase.Float, Math.Min(rhs.Type.Columns, lhs.Type.Columns)), line),
				Math.Min(rhs.Type.Columns, lhs.Type.Columns), padded);
			return new Typed(Cut($"({vector} * {lhs.Code})", padded, lhs.Type.Rows), CFxType.Vector(EFxBase.Float, lhs.Type.Rows));
		}
		if (lhs.Type.IsMatrix && rhs.Type.IsMatrix)
		{
			if (lhs.Type.Columns != rhs.Type.Rows || Math.Max(lhs.Type.Rows, lhs.Type.Columns) != Math.Max(rhs.Type.Rows, rhs.Type.Columns))
			{
				Problem(line, $"mul of a {lhs.Type} by a {rhs.Type}");
			}
			return new Typed($"({rhs.Code} * {lhs.Code})", CFxType.Matrix(EFxBase.Float, lhs.Type.Rows, rhs.Type.Columns));
		}
		Problem(line, $"mul of a {lhs.Type} by a {rhs.Type}");
		return new Typed("0.0", CFxType.Float);
	}

	private static string Pad(string code, int size, int padded)
	{
		if (size >= padded)
		{
			return code;
		}
		return $"vec{padded}({code}{string.Concat(Enumerable.Repeat(", 0.0", padded - size))})";
	}

	private static string Cut(string code, int padded, int size)
	{
		return size >= padded ? code : size == 1 ? $"{code}.x" : $"{code}.{"xyzw"[..size]}";
	}

	private static bool SameType(CFxType lhs, CFxType rhs)
	{
		return lhs.Base == rhs.Base && lhs.Rows == rhs.Rows && lhs.Columns == rhs.Columns && lhs.IsMatrixType == rhs.IsMatrixType && lhs.Name == rhs.Name;
	}

	private string Convert(Typed value, CFxType to, int line)
	{
		CFxType from = value.Type;
		if (SameType(from, to) || to.Base == EFxBase.Void)
		{
			return value.Code;
		}
		if (!from.IsNumeric || !to.IsNumeric)
		{
			if (!(from.Base == to.Base && from.Name == to.Name))
			{
				Problem(line, $"a {from} where a {to} is wanted");
			}
			return value.Code;
		}
		if (to.IsMatrix)
		{
			if (!from.IsMatrix)
			{
				Problem(line, $"a {from} where a {to} is wanted");
				return value.Code;
			}
			int fromSize = Math.Max(from.Rows, from.Columns);
			int toSize = Math.Max(to.Rows, to.Columns);
			return fromSize == toSize ? value.Code : $"{GlslType(to)}({value.Code})";
		}
		if (from.IsMatrix)
		{
			Problem(line, $"a {from} where a {to} is wanted");
			return value.Code;
		}
		string code = value.Code;
		int size = from.Columns;
		if (size > to.Columns)
		{
			code = $"{Parenthesised(code)}.{"xyzw"[..to.Columns]}";
			size = to.Columns;
		}
		else if (size < to.Columns && size > 1)
		{
			Problem(line, $"a {from} where a {to} is wanted");
			code = $"{GlslType(CFxType.Vector(from.Base, to.Columns))}({code}{string.Concat(Enumerable.Repeat(from.Base == EFxBase.Float ? ", 0.0" : from.Base == EFxBase.Int ? ", 0" : ", false", to.Columns - size))})";
			size = to.Columns;
		}
		if (from.Base != to.Base)
		{
			code = size == 1 ? ScalarConvert(code, from.Base, to.Base) : $"{GlslType(CFxType.Vector(to.Base, size))}({code})";
		}
		if (size == 1 && to.Columns > 1)
		{
			code = $"{GlslType(to)}({code})";
		}
		return code;
	}

	private static string ScalarConvert(string code, EFxBase from, EFxBase to)
	{
		if (to == EFxBase.Float && IntegerLiteral.IsMatch(code))
		{
			return code + ".0";
		}
		if (to == EFxBase.Float && code is "true" or "false")
		{
			return code == "true" ? "1.0" : "0.0";
		}
		if (to == EFxBase.Bool)
		{
			return from == EFxBase.Float ? $"({code} != 0.0)" : $"({code} != 0)";
		}
		return $"{(to == EFxBase.Float ? "float" : "int")}({code})";
	}

	private static string Parenthesised(string code)
	{
		return Regex.IsMatch(code, @"^[A-Za-z_][\w.\[\]]*$") ? code : $"({code})";
	}

	public static string GlslType(CFxType type)
	{
		if (type.Base == EFxBase.Struct)
		{
			return Rename(type.Name!);
		}
		if (type.Base == EFxBase.Void)
		{
			return "void";
		}
		if (type.Base == EFxBase.Sampler)
		{
			return type.Name == "samplerCUBE" ? "samplerCube" : "sampler2D";
		}
		if (type.IsMatrix)
		{
			int size = Math.Max(type.Rows, type.Columns);
			return size == 1 ? "float" : $"mat{size}";
		}
		string prefix = type.Base switch
		{
			EFxBase.Int => "i",
			EFxBase.Bool => "b",
			_ => "",
		};
		if (type.Columns == 1)
		{
			return type.Base switch
			{
				EFxBase.Int => "int",
				EFxBase.Bool => "bool",
				_ => "float",
			};
		}
		return $"{prefix}vec{type.Columns}";
	}

	private string Zero(CFxType type)
	{
		if (type.Base == EFxBase.Struct)
		{
			CFxStruct? found = _effect.Struct(type.Name!);
			if (found is null)
			{
				return Rename(type.Name!) + "()";
			}
			return $"{Rename(type.Name!)}({string.Join(", ", found.Fields.Select(candidate => candidate.ArraySize is { } size ? $"{GlslType(candidate.Type)}[{size}]({string.Join(", ", Enumerable.Repeat(Zero(candidate.Type), size))})" : Zero(candidate.Type)))})";
		}
		if (type.IsMatrix)
		{
			return $"{GlslType(type)}(0.0)";
		}
		string scalar = type.Base switch
		{
			EFxBase.Int => "0",
			EFxBase.Bool => "false",
			_ => "0.0",
		};
		return type.Columns == 1 ? scalar : $"{GlslType(type)}({scalar})";
	}

	private static bool IsVarying(string semantic) => semantic is not ("PSIZE" or "FOG");

	private static string VaryingName(string semantic) => "fx_v_" + semantic.ToLowerInvariant();

	private static string Normal(string semantic)
	{
		string upper = semantic.ToUpperInvariant();
		return upper switch
		{
			"COLOR" or "DIFFUSE" => "COLOR0",
			"SPECULAR" => "COLOR1",
			"TEXCOORD" => "TEXCOORD0",
			"POSITION0" => "POSITION",
			"NORMAL0" => "NORMAL",
			"DEPTH0" => "DEPTH",
			_ => upper,
		};
	}

	private IEnumerable<(string Semantic, CFxType Type)> Outputs(CFxFunction function)
	{
		if (function.ReturnSemantic is { } returned)
		{
			yield return (Normal(returned), function.ReturnType);
		}
		else if (function.ReturnType.Base == EFxBase.Struct && _effect.Struct(function.ReturnType.Name!) is { } type)
		{
			foreach (CFxField field in type.Fields.Where(candidate => candidate.Semantic is not null))
			{
				yield return (Normal(field.Semantic!), field.Type);
			}
		}
		foreach (CFxParameter parameter in function.Parameters.Where(candidate => candidate.Modifier is "out" or "inout"))
		{
			if (parameter.Semantic is { } semantic)
			{
				yield return (Normal(semantic), parameter.Type);
			}
			else if (parameter.Type.Base == EFxBase.Struct && _effect.Struct(parameter.Type.Name!) is { } structure)
			{
				foreach (CFxField field in structure.Fields.Where(candidate => candidate.Semantic is not null))
				{
					yield return (Normal(field.Semantic!), field.Type);
				}
			}
		}
	}

	private void WriteVertex(StringBuilder code, CFxFunction entry, CFxShaderBinding binding, Dictionary<string, CFxType> varyings,
		List<CShaderVertexInput> inputs)
	{
		_scopes = new Stack<Dictionary<string, Symbol>>();
		_scopes.Push(new Dictionary<string, Symbol>(StringComparer.Ordinal));
		code.Append("void main() {\n");
		if (Canvas)
		{
			code.Append("\tgl_Position = fx_canvas_transform * vec4(VERTEX, 1.0);\n\tfx_modulate = COLOR;\n");
		}
		var channels = new ChannelAllocator();
		bool readsColour = false;
		string Read(string semantic, CFxType type)
		{
			string normal = Normal(semantic);
			readsColour |= normal == "COLOR0";
			(string channel, string expression, CFxType given) = Canvas ? CanvasChannel(normal) : channels.For(normal, type);
			if (channel == "none") Problem(entry.Line, $"no vertex attribute for {normal}");
			if (!inputs.Any(input => input.Semantic == normal))
			{
				inputs.Add(new CShaderVertexInput(normal, channel, given.Columns));
			}
			if (!type.IsMatrix && !given.IsMatrix && type.Columns > given.Columns && given.Columns >= 1 && type.Columns <= 4)
			{
				var fill = new List<string> { expression };
				for (int component = given.Columns; component < type.Columns; component++)
				{
					fill.Add(component == 3 ? "1.0" : "0.0");
				}
				CFxType padded = CFxType.Vector(EFxBase.Float, type.Columns);
				return Convert(new Typed($"{GlslType(padded)}({string.Join(", ", fill)})", padded), type, entry.Line);
			}
			return Convert(new Typed(expression, given), type, entry.Line);
		}
		var arguments = new List<string>();
		var outputs = new List<(string Local, CFxParameter Parameter)>();
		int uniformIndex = 0;
		foreach (CFxParameter parameter in entry.Parameters)
		{
			if (parameter.Modifier == "uniform")
			{
				arguments.Add(uniformIndex < binding.Arguments.Count
					? Convert(Expression(binding.Arguments[uniformIndex++]), parameter.Type, entry.Line)
					: Zero(parameter.Type));
				continue;
			}
			if (parameter.Modifier is "out" or "inout")
			{
				string local = "fx_out_" + parameter.Name;
				code.Append('\t').Append(GlslType(parameter.Type)).Append(' ').Append(local).Append(" = ").Append(Zero(parameter.Type)).Append(";\n");
				outputs.Add((local, parameter));
				arguments.Add(local);
				continue;
			}
			arguments.Add(InputValue(parameter.Type, parameter.Semantic, Read));
		}
		bool returns = entry.ReturnType.Base != EFxBase.Void;
		string call = $"{Rename(entry.Name)}({string.Join(", ", arguments)})";
		if (returns)
		{
			code.Append('\t').Append(GlslType(entry.ReturnType)).Append(" fx_result = ").Append(call).Append(";\n");
		}
		else
		{
			code.Append('\t').Append(call).Append(";\n");
		}
		if (Canvas && readsColour)
		{
			code.Append("\tfx_modulate = vec4(1.0);\n");
		}
		bool position = false;
		void Write(string semantic, string expression, CFxType type)
		{
			string normal = Normal(semantic);
			if (normal == "POSITION")
			{
				if (!Canvas)
				{
					code.Append("\tgl_Position = ").Append(Convert(new Typed(expression, type), CFxType.Vector(EFxBase.Float, 4), entry.Line)).Append(";\n");
					if (_spatialAdapter is { } adapter) code.Append(adapter.PositionCode).Append('\n');
					else
					{
						code.Append("\tgl_Position.z = 2.0 * gl_Position.z - gl_Position.w;\n");
					}
				}
				position = true;
			}
			else if (varyings.TryGetValue(normal, out CFxType? varying))
			{
				string value = Convert(new Typed(expression, type), varying, entry.Line);
				if (normal.StartsWith("COLOR", StringComparison.Ordinal) && varying.Base == EFxBase.Float)
				{
					value = $"clamp({value}, 0.0, 1.0)";
				}
				code.Append('\t').Append(VaryingName(normal)).Append(" = ").Append(value).Append(";\n");
			}
		}
		if (returns)
		{
			WriteOutputs(entry.ReturnType, entry.ReturnSemantic, "fx_result", Write);
		}
		foreach ((string local, CFxParameter parameter) in outputs)
		{
			WriteOutputs(parameter.Type, parameter.Semantic, local, Write);
		}
		if (!position)
		{
			Problem(entry.Line, $"the vertex shader '{entry.Name}' gives no POSITION");
		}
		code.Append("}\n\n");
	}

	private void WriteOutputs(CFxType type, string? semantic, string value, Action<string, string, CFxType> write)
	{
		if (semantic is not null)
		{
			write(semantic, value, type);
			return;
		}
		if (type.Base == EFxBase.Struct && _effect.Struct(type.Name!) is { } structure)
		{
			foreach (CFxField field in structure.Fields.Where(candidate => candidate.Semantic is not null))
			{
				write(field.Semantic!, $"{value}.{Rename(field.Name)}", field.Type);
			}
		}
	}

	private string InputValue(CFxType type, string? semantic, Func<string, CFxType, string> read)
	{
		if (semantic is not null)
		{
			return read(semantic, type);
		}
		if (type.Base == EFxBase.Struct && _effect.Struct(type.Name!) is { } structure)
		{
			var fields = structure.Fields.Select(field => field.Semantic is null ? Zero(field.Type) : read(field.Semantic, field.Type));
			return $"{Rename(type.Name!)}({string.Join(", ", fields)})";
		}
		return Zero(type);
	}

	private void WriteFragment(StringBuilder code, CFxFunction entry, CFxShaderBinding binding, Dictionary<string, CFxType> varyings)
	{
		_scopes = new Stack<Dictionary<string, Symbol>>();
		_scopes.Push(new Dictionary<string, Symbol>(StringComparer.Ordinal));
		code.Append("void main() {\n");
		if (_spatialAdapter is { } adapter) code.Append(adapter.FragmentCode).Append('\n');
		string Read(string semantic, CFxType type)
		{
			string normal = Normal(semantic);
			if (normal == "POSITION")
			{
				return Zero(type);
			}
			if (normal == "VPOS")
			{
				return Convert(new Typed("gl_FragCoord", CFxType.Vector(EFxBase.Float, 4)), type, entry.Line);
			}
			if (normal == "VFACE")
			{
				return Convert(new Typed("(gl_FrontFacing ? 1.0 : -1.0)", CFxType.Float), type, entry.Line);
			}
			if (!varyings.TryGetValue(normal, out CFxType? varying))
			{
				Problem(entry.Line, $"the pixel shader '{entry.Name}' reads {normal}, which the vertex shader does not give");
				return Zero(type);
			}
			return type.Columns > varying.Columns && !type.IsMatrix
				? $"{GlslType(type)}({VaryingName(normal)}{string.Concat(Enumerable.Repeat(", 0.0", type.Columns - varying.Columns))})"
				: Convert(new Typed(VaryingName(normal), varying), type, entry.Line);
		}
		var arguments = new List<string>();
		var outputs = new List<(string Local, CFxParameter Parameter)>();
		int uniformIndex = 0;
		foreach (CFxParameter parameter in entry.Parameters)
		{
			if (parameter.Modifier == "uniform")
			{
				arguments.Add(uniformIndex < binding.Arguments.Count
					? Convert(Expression(binding.Arguments[uniformIndex++]), parameter.Type, entry.Line)
					: Zero(parameter.Type));
				continue;
			}
			if (parameter.Modifier is "out" or "inout")
			{
				string local = "fx_out_" + parameter.Name;
				code.Append('\t').Append(GlslType(parameter.Type)).Append(' ').Append(local).Append(" = ").Append(Zero(parameter.Type)).Append(";\n");
				outputs.Add((local, parameter));
				arguments.Add(local);
				continue;
			}
			arguments.Add(InputValue(parameter.Type, parameter.Semantic, Read));
		}
		string call = $"{Rename(entry.Name)}({string.Join(", ", arguments)})";
		bool returns = entry.ReturnType.Base != EFxBase.Void;
		if (returns)
		{
			code.Append('\t').Append(GlslType(entry.ReturnType)).Append(" fx_result = ").Append(call).Append(";\n");
		}
		else
		{
			code.Append('\t').Append(call).Append(";\n");
		}
		bool colour = false;
		void Write(string semantic, string expression, CFxType type)
		{
			string normal = Normal(semantic);
			if (normal == "COLOR0")
			{
				string value = Convert(new Typed(expression, type), CFxType.Vector(EFxBase.Float, 4), entry.Line);
				code.Append("\tvec4 fx_colour = ").Append(value).Append(";\n");
				WriteColour(code);
				colour = true;
			}
			else if (normal == "DEPTH")
			{
				code.Append("\tgl_FragDepth = ").Append(Convert(new Typed(expression, type), CFxType.Float, entry.Line)).Append(";\n");
			}
		}
		if (returns)
		{
			WriteOutputs(entry.ReturnType, entry.ReturnSemantic, "fx_result", Write);
		}
		foreach ((string local, CFxParameter parameter) in outputs)
		{
			WriteOutputs(parameter.Type, parameter.Semantic, local, Write);
		}
		if (!colour)
		{
			Problem(entry.Line, $"the pixel shader '{entry.Name}' gives no COLOR");
		}
		code.Append("}\n");
	}

	private void WriteFixedVertex(StringBuilder code, List<CShaderVertexInput> inputs)
	{
		inputs.Add(new CShaderVertexInput("POSITION", "VERTEX", Canvas ? 2 : 3));
		inputs.Add(new CShaderVertexInput("COLOR0", "COLOR", 4));
		inputs.Add(new CShaderVertexInput("TEXCOORD0", "UV", 2));
		if (Canvas)
		{
			code.Append("void main() {\n\tgl_Position = fx_canvas_transform * vec4(VERTEX, 1.0);\n\tfx_modulate = vec4(1.0);\n");
			code.Append('\t').Append(VaryingName("COLOR0")).Append(" = COLOR;\n");
			code.Append('\t').Append(VaryingName("TEXCOORD0")).Append(" = UV;\n");
			code.Append("}\n\n");
			return;
		}
		code.Append("uniform mat4 fx_fixed_transform;\n");
		code.Append("void main() {\n");
		code.Append("\tgl_Position = fx_fixed_transform * vec4(VERTEX, 1.0);\n");
		if (_spatialAdapter is { } adapter) code.Append(adapter.PositionCode).Append('\n');
		code.Append('\t').Append(VaryingName("COLOR0")).Append(" = COLOR;\n");
		code.Append('\t').Append(VaryingName("TEXCOORD0")).Append(" = UV;\n");
		code.Append("}\n\n");
	}

	private void WriteFixedFragment(StringBuilder code)
	{
		code.Append("void main() {\n");
		if (_spatialAdapter is { } adapter) code.Append(adapter.FragmentCode).Append('\n');
		string colour = VaryingName("COLOR0");
		code.Append("\tvec4 fx_colour = ").Append(Canvas ? $"texture(fx_drawn, {VaryingName("TEXCOORD0")}) * {colour}" : colour).Append(";\n");
		WriteColour(code);
		code.Append("}\n");
	}

	private (string Channel, string Expression, CFxType Type) CanvasChannel(string semantic)
	{
		switch (semantic)
		{
			case "POSITION":
				return ("VERTEX", "vec4(VERTEX.xy, 0.0, 1.0)", CFxType.Vector(EFxBase.Float, 4));
			case "TEXCOORD0":
				return ("UV", "UV", CFxType.Vector(EFxBase.Float, 2));
			case "COLOR0":
				return ("COLOR", "COLOR", CFxType.Vector(EFxBase.Float, 4));
		}
		if (_canvasCustom.TryGetValue(semantic, out string? given))
		{
			return (given, given, CFxType.Vector(EFxBase.Float, 4));
		}
		if (_canvasCustom.Count < CanvasCustomChannels.Length)
		{
			string channel = CanvasCustomChannels[_canvasCustom.Count];
			_canvasCustom[semantic] = channel;
			return (channel, channel, CFxType.Vector(EFxBase.Float, 4));
		}
		Problem(0, $"the canvas gives no {semantic}; it is nought");
		return ("none", "vec4(0.0)", CFxType.Vector(EFxBase.Float, 4));
	}

	private static readonly string[] CanvasCustomChannels = { "CUSTOM0", "CUSTOM1" };

	private readonly Dictionary<string, string> _canvasCustom = new(StringComparer.Ordinal);

	private sealed class ChannelAllocator
	{
		private readonly Dictionary<string, (string Channel, string Expression, CFxType Type)> _given = new(StringComparer.Ordinal);
		private readonly Queue<string> _uv = new(new[] { "UV", "UV2" });
		private readonly Queue<string> _custom = new(new[] { "CUSTOM0", "CUSTOM1", "CUSTOM2", "CUSTOM3" });

		public (string Channel, string Expression, CFxType Type) For(string semantic, CFxType wanted)
		{
			if (_given.TryGetValue(semantic, out var known))
			{
				return known;
			}
			(string, string, CFxType) result = semantic switch
			{
				"POSITION" when wanted.Columns == 4 && !wanted.IsMatrix && _custom.Count > 0 => Custom(),
				"POSITION" => ("VERTEX", "VERTEX", CFxType.Vector(EFxBase.Float, 3)),
				"COLOR0" => ("COLOR", "COLOR", CFxType.Vector(EFxBase.Float, 4)),
				_ => Other(wanted),
			};
			_given[semantic] = result;
			return result;
		}

		private (string, string, CFxType) Custom()
		{
			string channel = _custom.Dequeue();
			return (channel, channel, CFxType.Vector(EFxBase.Float, 4));
		}

		private (string, string, CFxType) Other(CFxType wanted)
		{
			if (wanted.Columns <= 2 && !wanted.IsMatrix && _uv.Count > 0)
			{
				string channel = _uv.Dequeue();
				return (channel, channel, CFxType.Vector(EFxBase.Float, 2));
			}
			if (_custom.Count > 0)
			{
				string channel = _custom.Dequeue();
				return (channel, channel, CFxType.Vector(EFxBase.Float, 4));
			}
			return ("none", "vec4(0.0)", CFxType.Vector(EFxBase.Float, 4));
		}
	}
}
