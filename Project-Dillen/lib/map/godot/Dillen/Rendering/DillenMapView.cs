using Godot;

namespace Dillen.Rendering;

/// <summary>
/// Native map-camera state at the renderer boundary. CameraTransform is the
/// inverse of Dillen's row-major BuildMapViewMatrix(CameraInGridSpace(camera));
/// it is a world transform, not an OpenGL clip matrix. Godot supplies its own
/// backend-correct projection, including reverse Z and the viewport Y convention.
/// </summary>
public readonly record struct DillenMapView(
    double LookAtU,
    double LookAtV,
    double Distance,
    double Bend,
    Transform3D CameraTransform,
    Vector2I Viewport,
    float FieldOfViewDegrees = 45f,
    float Near = 0.01f,
    float Far = 100f);
