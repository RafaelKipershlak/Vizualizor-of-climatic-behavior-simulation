#include "Camera.h"
#include <cmath>

Camera::Camera(uint32_t surfaceWidth, uint32_t surfaceHeight)
{
    fovDegrees = 60.0f;
    fovRadians = fovDegrees * (3.14159265358979323846f / 180.0f);
    f = 1.0f / std::tan(fovRadians / 2.0f);
    aspect = static_cast<float>(surfaceWidth) / static_cast<float>(surfaceHeight);
    farPlane = 100.0f;
    nearPlane = 0.1f;

    cameraYawDegrees = 0.0f;
    cameraYaw = cameraYawDegrees * (3.14159265358979323846f / 180.0f);
    c = std::cos(cameraYaw);
    s = std::sin(cameraYaw);

    cameraPitchDegrees = 0.0f; // 1. Add pitch tracking
    pitch = cameraPitchDegrees * (3.14159265358979323846f / 180.0f);
    cp = std::cos(pitch);
    sp = std::sin(pitch);

    lastMouseX = 0.0;
    lastMouseY = 0.0;

    firstMouse = true;

    mouseSensitivity = 0.1f;

    cameraPosForward = -5.0f;
    cameraPosRight = 0.0f;
    cameraPosUp = 0.0f;
}

void Camera::updateCameraYaw(double mouseX, double mouseY) 
{
    if (firstMouse)
    {
        lastMouseX = mouseX;
        lastMouseY = mouseY;
        firstMouse = false;
    }

    double deltaX = mouseX - lastMouseX;
    double deltaY = mouseY - lastMouseY;

    lastMouseX = mouseX;
    lastMouseY = mouseY;

    // Update camera angles
    cameraYawDegrees -= static_cast<float>(deltaX) * mouseSensitivity;
    cameraPitchDegrees += static_cast<float>(deltaY) * mouseSensitivity;
}

void Camera::updateCameraPan(double mouseX, double mouseY)
{
    if (firstMouse)
    {
        lastMouseX = mouseX;
        lastMouseY = mouseY;
        firstMouse = false;
        return;
    }

    const double deltaX = mouseX - lastMouseX;
    const double deltaY = mouseY - lastMouseY;

    lastMouseX = mouseX;
    lastMouseY = mouseY;

    constexpr float panSensitivity = 0.01f;

    cameraPosRight -= static_cast<float>(deltaX) * panSensitivity;
    cameraPosUp += static_cast<float>(deltaY) * panSensitivity;
}

void Camera::updateZoom(float units)
{
    constexpr float minDistance = -0.5f;
    constexpr float maxDistance = -100.0f;

    cameraPosForward += units;

    cameraPosForward = std::clamp(
        cameraPosForward,
        maxDistance,
        minDistance
    );
}

void Camera::updateCameraYaw()
{
    cameraYaw = cameraYawDegrees * (3.14159265358979323846f / 180.0f);
    c = std::cos(cameraYaw);
    s = std::sin(cameraYaw);
}

void Camera::updateCameraPitch()
{
    pitch = cameraPitchDegrees * (3.14159265358979323846f / 180.0f);
    cp = std::cos(pitch);
    sp = std::sin(pitch);
}

void Camera::updateAspectRatio(uint32_t width, uint32_t height)
{
    if (height == 0)
        return;

    aspect = static_cast<float>(width) / static_cast<float>(height);
}

static Camera::Mat4 multiplyMat4(const Camera::Mat4& a, const Camera::Mat4& b)
{
    Camera::Mat4 result{};
    // Column-major: result[col][row] = sum_k a[k][row] * b[col][k]
    for (int col = 0; col < 4; ++col)
    {
        for (int row = 0; row < 4; ++row)
        {
            result[col][row] =
                a[0][row] * b[col][0] +
                a[1][row] * b[col][1] +
                a[2][row] * b[col][2] +
                a[3][row] * b[col][3];
        }
    }
    return result;
}

Camera::FrustumPlanes Camera::getFrustumPlanes() const
{
    const Mat4 vp = multiplyMat4(getProjectionMatrix(), getViewMatrix());

    auto getRow = [&](int r) -> std::array<float, 4>
    {
        return { vp[0][r], vp[1][r], vp[2][r], vp[3][r] };
    };

    auto addRow = [](const std::array<float, 4>& a, const std::array<float, 4>& b) -> std::array<float, 4>
    {
        return { a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3] };
    };

    auto subRow = [](const std::array<float, 4>& a, const std::array<float, 4>& b) -> std::array<float, 4>
    {
        return { a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3] };
    };

    const auto r0 = getRow(0);
    const auto r1 = getRow(1);
    const auto r2 = getRow(2);
    const auto r3 = getRow(3);

    FrustumPlanes planes = {
        addRow(r3, r0), // Left
        subRow(r3, r0), // Right
        addRow(r3, r1), // Bottom
        subRow(r3, r1), // Top
        r2,             // Near (Vulkan [0, 1] depth)
        subRow(r3, r2)  // Far
    };

    for (auto& p : planes)
    {
        const float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        if (len > 0.0f)
        {
            p[0] /= len;
            p[1] /= len;
            p[2] /= len;
            p[3] /= len;
        }
    }

    return planes;
}