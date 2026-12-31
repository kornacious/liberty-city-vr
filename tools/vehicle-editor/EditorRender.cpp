#include "EditorState.h"
#include "XrMath.h"

namespace {
rw::Texture *gFontTexture = nullptr;

rw::Texture *ensurePanelFontTexture() {
    if (gFontTexture)
        return gFontTexture;
    unsigned char *pixels = nullptr;
    int texW = 0, texH = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &texW, &texH);
    if (!pixels || texW <= 0 || texH <= 0)
        return nullptr;
    rw::Image *img = rw::Image::create(texW, texH, 32);
    if (!img)
        return nullptr;
    img->allocate();
    std::memcpy(img->pixels, pixels, size_t(texW) * size_t(texH) * 4u);
    rw::Raster *raster = rw::Raster::createFromImage(img);
    img->destroy();
    if (!raster)
        return nullptr;
    gFontTexture = rw::Texture::create(raster);
    if (gFontTexture)
        gFontTexture->setFilter(rw::Texture::LINEAR);
    return gFontTexture;
}
} // namespace

void shutdownEditorRender() {
    if (gFontTexture) {
        gFontTexture->destroy();
        gFontTexture = nullptr;
    }
}

bool visible(rw::Atomic *a) {
    std::string n = lower(node(a->getFrame()));
    if (n.find("_vlo") != n.npos || n.find("_lo") != n.npos || n.find("_dam") != n.npos ||
        n.find("_l1") != n.npos || n.find("_l2") != n.npos)
        return false;
    for (auto f = a->getFrame(); f; f = f->getParent()) {
        std::string name = lower(node(f));
        if (name.size() >= 6 && name.substr(0, 5) == "extra" && name[5] >= '1' && name[5] <= '6')
            return extras[name[5] - '1'];
    }
    return true;
}
void renderModel() {
    if (!clump)
        return;
    rw::SetRenderState(rw::CULLMODE, rw::CULLNONE);
    rw::SetRenderState(rw::ZTESTENABLE, 1);
    rw::SetRenderState(rw::ZWRITEENABLE, 1);
    FORLIST(link, clump->atomics) {
        auto a = rw::Atomic::fromClump(link);
        if (visible(a))
            a->render();
    }
    for (auto c : wheelClumps) {
        FORLIST(link, c->atomics) {
            auto a = rw::Atomic::fromClump(link);
            if (visible(a))
                a->render();
        }
    }
}
static rw::RWDEVICE::Im3DVertex vertex(Vec p, rw::RGBA c, float u = 0, float v = 0) {
    rw::RWDEVICE::Im3DVertex a;
    a.position = rwv(p);
    a.setColor(c.red, c.green, c.blue, c.alpha);
    a.setU(u);
    a.setV(v);
    return a;
}
static void lines(const std::vector<Vec> &points, rw::RGBA color) {
    std::vector<rw::RWDEVICE::Im3DVertex> verts;
    for (auto p : points)
        verts.push_back(vertex(p, color));
    if (verts.empty())
        return;
    rw::SetRenderStatePtr(rw::TEXTURERASTER, nullptr);
    rw::im3d::Transform(verts.data(), (int)verts.size(), nullptr,
                        rw::im3d::VERTEXXYZ | rw::im3d::VERTEXRGBA);
    rw::im3d::RenderPrimitive(rw::PRIMTYPELINELIST);
    rw::im3d::End();
}
static void quad(Vec tl, Vec tr, Vec br, Vec bl, rw::RGBA color, rw::Raster *texture = nullptr,
                 float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1) {
    rw::RWDEVICE::Im3DVertex vertices[] = {vertex(tl, color, u0, v0), vertex(tr, color, u1, v0),
                                           vertex(br, color, u1, v1), vertex(tl, color, u0, v0),
                                           vertex(br, color, u1, v1), vertex(bl, color, u0, v1)};
    rw::SetRenderStatePtr(rw::TEXTURERASTER, texture);
    rw::im3d::Transform(vertices, 6, nullptr, rw::im3d::EVERYTHING);
    rw::im3d::RenderPrimitive(rw::PRIMTYPETRILIST);
    rw::im3d::End();
}
static void panelText(const Basis &p, float width, float height, const char *text) {
    auto font = ImGui::GetFont();
    auto texture = ensurePanelFontTexture();
    if (!font || !texture)
        return;
    float scale = width / (float)std::max<size_t>(std::strlen(text) * 8, 40), x = -width * .44f;
    for (const char *c = text; *c; c++) {
        auto glyph = font->FindGlyph((unsigned char)*c);
        if (!glyph)
            continue;
        Vec origin = p.position - p.forward * .0005f;
        auto pt = [&](float gx, float gy) {
            return origin + p.right * (x + gx * scale) + p.up * (height * .35f - gy * scale);
        };
        quad(pt(glyph->X0, glyph->Y0), pt(glyph->X1, glyph->Y0), pt(glyph->X1, glyph->Y1),
             pt(glyph->X0, glyph->Y1), rw::makeRGBA(100, 255, 180, 255), texture->raster, glyph->U0,
             glyph->V0, glyph->U1, glyph->V1);
        x += glyph->AdvanceX * scale;
    }
}
bool mirrorParent(int mirror, Basis &parent) {
    auto *frame = findFrame(clump->getFrame(), VehicleMirrors::mountName(assets.vehicles[selected].id, mirror));
    if (!frame) return false;
    const auto *m = frame->getLTM();
    parent.position = {m->pos.x, m->pos.y, m->pos.z};
    parent.right = {m->right.x, m->right.y, m->right.z};
    parent.forward = {m->up.x, m->up.y, m->up.z};
    parent.up = {m->at.x, m->at.y, m->at.z};
    return true;
}
VehicleMirrors::Fit mirrorFit(int mirror) {
    const auto *fit = VehicleMirrors::findFit(set, assets.vehicles[selected].id, mirror);
    return fit ? *fit : VehicleMirrors::fallback(mirror);
}
void renderMirrorPlacements(const Values &v) {
    for (int mirror = 0; mirror < VehicleMirrors::Count; mirror++) {
        const bool active = element == 8 + mirror;
        if (!active && !v.at(VehicleMirrors::key(mirror, 0))) continue;
        Basis parent;
        if (!mirrorParent(mirror, parent)) continue;
        const auto fit = mirrorFit(mirror);
        const auto pose = VehicleMirrors::mounted(fit, parent, v);
        const float width = v.at(VehicleMirrors::key(mirror, 7))*.005f;
        const float height = v.at(VehicleMirrors::key(mirror, 8))*.005f;
        const Vec centre = pose.position - pose.forward*.0015f;
        std::vector<Vec> outline;
        for (int i = 0; i < fit.corners; i++) {
            for (int c : {i, (i+1)%fit.corners})
                outline.push_back(centre + pose.right*(fit.outline[c][0]*width) +
                                  pose.up*(fit.outline[c][1]*height));
        }
        lines(outline, active ? rw::makeRGBA(255, 180, 40, 255) : rw::makeRGBA(70, 210, 220, 255));
        if (active) {
            const auto aim = VehicleMirrors::aimed(pose, mirror, v);
            lines({centre, centre-aim.forward*.25f}, rw::makeRGBA(70, 210, 220, 255));
        }
    }
}
void renderPlacement() {
    if (selected < 0 || !clump || fingerprintNow.empty())
        return;
    auto &car = assets.vehicles[selected];
    if (!car.supported())
        return;
    auto v = values(true);
    Basis w = wheel(seat, car.boat(), v);
    rw::SetRenderState(rw::ZTESTENABLE, 1);
    rw::SetRenderState(rw::ZWRITEENABLE, 0);
    rw::SetRenderState(rw::VERTEXALPHA, 1);
    rw::SetRenderState(rw::SRCBLEND, rw::BLENDSRCALPHA);
    rw::SetRenderState(rw::DESTBLEND, rw::BLENDINVSRCALPHA);
    if (showHud || element >= 8) renderMirrorPlacements(v);
    if (showWheel && v["WheelVisible"]) {
        std::vector<Vec> points;
        for (int i = 0; i < 96; i++) {
            float a = i * 6.2831853f / 96, b = (i + 1) * 6.2831853f / 96;
            points.push_back(w.position +
                             (w.right * std::cos(a) + w.up * std::sin(a)) * (v["WheelRadius"] * .01f));
            points.push_back(w.position +
                             (w.right * std::cos(b) + w.up * std::sin(b)) * (v["WheelRadius"] * .01f));
        }
        for (int i = 0; i < 3; i++) {
            float a = (steering + i * 120) * .0174532925f;
            points.push_back(w.position);
            points.push_back(w.position +
                             (w.right * std::cos(a) + w.up * std::sin(a)) * (v["WheelRadius"] * .01f));
        }
        lines(points, rw::makeRGBA(255, 180, 40, 255));
    }
    if (showHud) {
        auto d = dashboard(w, v);
        static const float widths[] = {.115f, .130f, .055f, .070f};
        const char *text[] = {"N  +  MAP", "100  $000500", "12:30", "17 / 120"};
        for (int n = 0; n < 5; n++) {
            Basis p = n == 4 ? radio(seat, assets.vehicles[selected].boat(), v) : panel(d, v, n);
            float width = n == 4 ? .40f * v["RadioSize"] * .01f
                                 : widths[n] * v[std::string(panelName(n)) + "Size"] * .01f *
                                       v["DashSize"] * .01f,
                  height = width * (n == 0   ? 1
                                    : n == 4 ? .5f
                                             : .42f);
            quad(p.position - p.right * (width / 2) + p.up * (height / 2),
                 p.position + p.right * (width / 2) + p.up * (height / 2),
                 p.position + p.right * (width / 2) - p.up * (height / 2),
                 p.position - p.right * (width / 2) - p.up * (height / 2), rw::makeRGBA(8, 20, 23, 230));
            panelText(p, width, height, n == 4 ? "RADIO   MUSIC   <<  >  >>" : text[n]);
        }
    }
    if (showHud) {
        auto p = namedPanel(dashboard(w, v), v, "Speedometer");
        float scale = v["SpeedometerSize"] * .01f * v["DashSize"] * .01f;
        static Speedometer::Mesh mesh;
        // Placement preview uses a sample handling estimate, not live simulation.
        Speedometer::build(mesh, speedometerAnalog, speedometerMetric, speedometerPreviewKmh,
                           Speedometer::dialMaximum(180.f, speedometerMetric));
        std::vector<rw::RWDEVICE::Im3DVertex> verts;
        for (const auto &a : mesh.vertices) {
            Vec point = p.position + (p.right*a.x + p.up*a.y - p.forward*a.z)*scale;
            verts.push_back(vertex(point, rw::makeRGBA(a.color.r, a.color.g, a.color.b, 255)));
        }
        rw::SetRenderStatePtr(rw::TEXTURERASTER, nullptr);
        rw::SetRenderState(rw::CULLMODE, rw::CULLNONE);
        rw::SetRenderState(rw::ZWRITEENABLE, 1);
        rw::im3d::Transform(verts.data(), (int)verts.size(), nullptr, rw::im3d::VERTEXXYZ | rw::im3d::VERTEXRGBA);
        rw::im3d::RenderPrimitive(rw::PRIMTYPETRILIST);
        rw::im3d::End();
    }
    rw::SetRenderState(rw::ZWRITEENABLE, 1);
}

void gizmo() {
    if (layer && effectivePreview && store.personal.entries.count(currentSection()) &&
        !store.personal.entries.at(currentSection()).empty())
        return;
    if (selected < 0 || !clump || fingerprintNow.empty() || !assets.available[set] ||
        !assets.vehicles[selected].supported())
        return;
    auto v = values();
    auto w = wheel(seat, assets.vehicles[selected].boat(), v), d = dashboard(w, v);
    Basis radioParent;
    radioParent.position = seat;
    if (!assets.vehicles[selected].boat())
        radioParent.position.x = -seat.x;
    const bool isMirror = element >= 8;
    if (isMirror && mirrorPick >= 0) return;
    const int mirror = element - 8;
    Basis mount;
    if (isMirror && !mirrorParent(mirror, mount)) return;
    const auto fit = isMirror ? mirrorFit(mirror) : VehicleMirrors::Fit{};
    Basis b = isMirror       ? VehicleMirrors::mounted(fit, mount, v)
              : element == 0 ? w
              : element == 1 ? d
              : element == 6 ? radio(seat, assets.vehicles[selected].boat(), v)
              : element == 7 ? namedPanel(d, v, "Speedometer")
                             : panel(d, v, element - 2);
    float m[16] = {
        b.right.x,    b.right.y,    b.right.z,    0, b.up.x,       b.up.y,       b.up.z,       0,
        -b.forward.x, -b.forward.y, -b.forward.z, 0, b.position.x, b.position.y, b.position.z, 1};
    // OpenGL-convention view/projection matrices matching the Vulkan camera frustum.
    ImGuizmo::SetRect(0, 0, (float)viewportWidth, (float)viewportHeight);
    ImGuizmo::Manipulate(gizmoView, gizmoProj,
                         operation == 0 ? ImGuizmo::TRANSLATE : ImGuizmo::ROTATE, ImGuizmo::WORLD, m);
    if (ImGuizmo::IsUsing()) {
        remember();
        Vec p(m[12], m[13], m[14]);
        if (operation == 0) {
            if (isMirror) {
                const Vec delta = p - mount.point(fit.centre);
                setValue(VehicleMirrors::key(mirror, 1), dot(delta, mount.right)*100);
                setValue(VehicleMirrors::key(mirror, 2), dot(delta, mount.forward)*100);
                setValue(VehicleMirrors::key(mirror, 3), dot(delta, mount.up)*100);
            } else if (element == 0) {
                Vec base = seat;
                if (!assets.vehicles[selected].boat())
                    base.x = -base.x;
                base = base + Vec(0, .33f, .30f);
                p = (p - base) * 100;
                setValue("WheelX", p.x);
                setValue("WheelY", p.y);
                setValue("WheelZ", p.z);
            } else {
                Basis parent = element == 1   ? (v["DashFollowWheel"] ? w : Basis())
                               : element == 6 ? radioParent
                                              : d;
                Vec delta = p - parent.position;
                float scale = element == 1 || element == 6 ? 1 : v["DashSize"] * .01f;
                p = Vec(dot(delta, parent.right), dot(delta, parent.forward), dot(delta, parent.up)) *
                    (100 / scale);
                std::string prefix = element == 1   ? "Dash"
                                     : element == 6 ? "Radio"
                                     : element == 7 ? "Speedometer"
                                                    : panelName(element - 2);
                setValue(prefix + "X", p.x);
                setValue(prefix + "Y", p.y);
                setValue(prefix + "Z", p.z);
            }
        } else {
            // Extract intrinsic X/Z/Y (right/up/forward) Euler angles in parent space.
            Basis parent = isMirror       ? mount
                           : element == 0 ? Basis()
                           : element == 1 ? (v["DashFollowWheel"] ? w : Basis())
                           : element == 6 ? radioParent
                                          : d;
            Basis rotated;
            rotated.right = Vec(m[0], m[1], m[2]);
            rotated.forward = Vec(-m[8], -m[9], -m[10]);
            rotated.up = Vec(m[4], m[5], m[6]);
            if (isMirror) {
                for (int field = 4; field <= 6; field++) v[VehicleMirrors::key(mirror, field)] = 0;
                parent = VehicleMirrors::mounted(fit, mount, v);
            }
            auto angles = relativeAngles(rotated, parent);
            std::string prefix = isMirror       ? VehicleMirrors::prefixes[mirror]
                                 : element == 0   ? "Wheel"
                                 : element == 1 ? "Dash"
                                 : element == 6 ? "Radio"
                                     : element == 7 ? "Speedometer"
                                                : panelName(element - 2);
            setValue(prefix + "Pitch", angles.x);
            setValue(prefix + "Yaw", angles.y);
            setValue(prefix + "Roll", angles.z);
        }
    }
}

void fitPickedMirror(int mirror, Vec origin, Vec direction) {
    Basis mount;
    if (!clump || !mirrorParent(mirror, mount)) {
        message = "This model has no mount for that mirror.";
        return;
    }
    rw::Geometry *geometry = nullptr;
    auto *frame = findFrame(clump->getFrame(), VehicleMirrors::mountName(assets.vehicles[selected].id, mirror));
    FORLIST(link, clump->atomics) {
        auto *atomic = rw::Atomic::fromClump(link);
        if (atomic->getFrame() == frame) {
            geometry = atomic->geometry;
            break;
        }
    }
    if (!geometry || !geometry->triangles || !geometry->morphTargets ||
        !geometry->morphTargets[0].vertices) return;
    const auto *vertices = geometry->morphTargets[0].vertices;
    const auto point = [&](int index) {
        const auto &v = vertices[index];
        return Vec(v.x, v.y, v.z);
    };
    const auto local = [&](Vec v) {
        return Vec(dot(v, mount.right), dot(v, mount.forward), dot(v, mount.up));
    };
    origin = local(origin-mount.position);
    direction = local(direction);
    int hit = -1;
    float nearest = 200.0f;
    for (int i = 0; i < geometry->numTriangles; i++) {
        const auto &face = geometry->triangles[i];
        const Vec a = point(face.v[0]), b = point(face.v[1])-a, c = point(face.v[2])-a;
        const Vec perpendicular = cross(direction, c);
        const float det = dot(b, perpendicular);
        if (std::abs(det) < 1e-7f) continue;
        const Vec offset = origin-a;
        const float u = dot(offset, perpendicular)/det;
        const Vec q = cross(offset, b);
        const float v = dot(direction, q)/det;
        const float distance = dot(c, q)/det;
        if (u >= 0 && v >= 0 && u+v <= 1 && distance > .01f && distance < nearest) {
            nearest = distance;
            hit = i;
        }
    }
    if (hit < 0) {
        message = "No face hit on the selected mirror's mount.";
        return;
    }
    const auto &seed = geometry->triangles[hit];
    const Vec anchor = point(seed.v[0]);
    Vec normal = unit(cross(point(seed.v[1])-anchor, point(seed.v[2])-anchor));
    if (dot(normal, direction) > 0) normal = normal*-1;
    const Vec right = unit(cross(normal*-1, Vec(0,0,1)));
    const Vec up = cross(right, normal*-1);

    // Grow through coplanar neighbours on the same material. Match positions
    // at UV seams, where RenderWare can have duplicated vertex indices.
    std::vector<int> patch{hit};
    std::vector<bool> visited(geometry->numTriangles, false);
    visited[hit] = true;
    float xmin = 1e3f, xmax = -1e3f, ymin = 1e3f, ymax = -1e3f;
    for (size_t i = 0; i < patch.size() && patch.size() <= 128; i++) {
        const auto &triangle = geometry->triangles[patch[i]];
        for (int index : triangle.v) {
            const Vec v = point(index)-anchor;
            const float x = dot(v, right), y = dot(v, up);
            xmin = std::min(xmin, x);
            xmax = std::max(xmax, x);
            ymin = std::min(ymin, y);
            ymax = std::max(ymax, y);
        }
        for (int j = 0; j < geometry->numTriangles; j++) {
            const auto &candidate = geometry->triangles[j];
            if (visited[j] || candidate.matId != seed.matId) continue;
            int shared = 0;
            for (int index : candidate.v) {
                const Vec p = point(index);
                if (std::abs(dot(p-anchor, normal)) > .004f) { shared = 0; break; }
                for (int edge : triangle.v) {
                    const Vec delta = p-point(edge);
                    if (dot(delta, delta) < 1e-6f) { shared++; break; }
                }
            }
            if (shared >= 2) {
                visited[j] = true;
                patch.push_back(j);
            }
        }
    }
    const float width = (xmax-xmin)*100, height = (ymax-ymin)*100;
    if (patch.size() > 128 || width < 2 || width > 70 || height < 2 || height > 70) {
        message = "That surface is outside the mirror size range. Pick the mirror glass.";
        return;
    }

    auto v = values();
    const auto fit = mirrorFit(mirror);
    for (int field = 4; field <= 6; field++) v[VehicleMirrors::key(mirror, field)] = 0;
    Basis neutral = VehicleMirrors::mounted(fit, Basis(), v), picked;
    picked.right = right;
    picked.up = up;
    picked.forward = normal*-1;
    const Vec angles = relativeAngles(picked, neutral);
    const Vec offset = (anchor + right*((xmin+xmax)*.5f) + up*((ymin+ymax)*.5f) - fit.centre)*100.0f;
    const float fields[] = {1, offset.x, offset.y, offset.z, angles.x, angles.y, angles.z, width, height};
    remember();
    for (int field = 0; field < 9; field++) setValue(VehicleMirrors::key(mirror, field), fields[field]);
    mirrorPick = -1;
    message = "Mirror placement fitted to the selected face.";
}


void drawUiOverlay() {
    ImGuizmo::BeginFrame();
    ui();
    gizmo();
}

void draw(float dt) {
    auto &io = ImGui::GetIO();
    const auto &in = Desktop::Input();
    static bool escPrev = false;
    const bool escNow = in.focused && in.keys[Desktop::Key_Escape];
    if (escNow && !escPrev)
        closeRequested = true;
    escPrev = escNow;

    if (Desktop::Settings().vsync != vsync) {
        Desktop::Settings().vsync = vsync;
        Desktop::RequestResize();
    }

    Vec forward(std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
    Vec right = unit(cross(forward, Vec(0, 0, 1))), up = cross(right, forward);
    float mouseX = io.MouseDelta.x * (invertX ? -1.f : 1.f),
          mouseY = io.MouseDelta.y * (invertY ? -1.f : 1.f);
    if (!io.WantCaptureMouse && !ImGuizmo::IsUsing()) {
        if (io.MouseDown[1]) {
            yaw -= mouseX * .005f * rotationSensitivity;
            pitch = std::max(-1.5f, std::min(1.5f, pitch - mouseY * .005f * rotationSensitivity));
            forward =
                Vec(std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
            right = unit(cross(forward, Vec(0, 0, 1)));
            up = cross(right, forward);
            if (orbit) {
                float radius = std::max(1.f, std::sqrt(dot(eye, eye)));
                eye = forward * (-radius);
            }
        }
        if (io.MouseDown[2])
            eye = eye + right * (-mouseX * .005f * panSensitivity) +
                  up * (mouseY * .005f * panSensitivity);
        eye = eye + forward * (io.MouseWheel * .15f);
    }
    if (!io.WantCaptureKeyboard) {
        float step = dt * (io.KeyShift ? 4 : 1);
        if (io.KeysDown['W'])
            eye = eye + forward * step;
        if (io.KeysDown['S'])
            eye = eye - forward * step;
        if (io.KeysDown['A'])
            eye = eye - right * step;
        if (io.KeysDown['D'])
            eye = eye + right * step;
    }

    unsigned clientW = 0, clientH = 0;
    Desktop::ClientSize(clientW, clientH);
    if (clientW > 0 && clientH > 0) {
        viewportWidth = (int)clientW;
        viewportHeight = (int)clientH;
    }
    const float w = std::max(1.f, (float)viewportWidth);
    const float hPx = std::max(1.f, (float)viewportHeight);

    // RenderWare cameras store the screen-left axis in matrix.right.
    auto frame = camera->getFrame();
    frame->matrix.right = rwv(right * (-1));
    frame->matrix.up = rwv(up);
    frame->matrix.at = rwv(forward);
    frame->matrix.pos = rwv(eye);
    frame->matrix.update();
    frame->updateObjects();

    const float nearClip = 0.01f;
    const float farClip = 200.0f;
    const float tanHalfX = std::tan(fov * .00872664626f);
    const float tanHalfY = tanHalfX * hPx / w;
    rw::V2d vw = {tanHalfX, tanHalfY};
    camera->setViewWindow(&vw);

    // Column-major OpenGL-convention view & projection matrices for ImGuizmo.
    const float viewMat[16] = {
        right.x, up.x, -forward.x, 0.f,
        right.y, up.y, -forward.y, 0.f,
        right.z, up.z, -forward.z, 0.f,
        -dot(right, eye), -dot(up, eye), dot(forward, eye), 1.f
    };
    float projMat[16] = {};
    projMat[0] = 1.f / tanHalfX;
    projMat[5] = 1.f / tanHalfY;
    projMat[10] = -(farClip + nearClip) / (farClip - nearClip);
    projMat[11] = -1.f;
    projMat[14] = -(2.f * farClip * nearClip) / (farClip - nearClip);
    std::memcpy(gizmoView, viewMat, sizeof(gizmoView));
    std::memcpy(gizmoProj, projMat, sizeof(gizmoProj));

    // Vulkan mono projection matching the exact same frustum.
    XrPosef xrPose{};
    xrPose.orientation.w = 1.0f;
    const float halfX = std::atan(tanHalfX);
    const float halfY = std::atan(tanHalfY);
    XrFovf xrFov{-halfX, halfX, halfY, -halfY};
    const XrMath::Mat4 vp = XrMath::multiply(
        XrMath::projectionFromFov(xrFov, nearClip, farClip),
        XrMath::viewFromPose(xrPose));
    rw::vulkan::setStereoViewProjection(vp.m, vp.m);

    camera->beginUpdate();
    renderModel();
    if (mirrorPick >= 0 && (mirrorPickModel != selected || mirrorPickSet != set || element != 8+mirrorPick))
        mirrorPick = -1;
    if (mirrorPick >= 0 && !io.WantCaptureMouse && ImGui::IsMouseClicked(0)) {
        const float x = (2 * io.MousePos.x / std::max(1.0f, io.DisplaySize.x) - 1) * vw.x;
        const float y = (1 - 2 * io.MousePos.y / std::max(1.0f, io.DisplaySize.y)) * vw.y;
        fitPickedMirror(mirrorPick, eye, unit(forward + right * x + up * y));
    }
    renderPlacement();
    camera->endUpdate();

    savePreferences();
    if (smokeAll) {
        int total = (int)assets.vehicles.size() * 2;
        while (smokeIndex < total) {
            int index = smokeIndex++;
            set = editor::visibleModelSets[index / (int)assets.vehicles.size()];
            selected = index % (int)assets.vehicles.size();
            if (assets.available[set] && assets.vehicles[selected].supported()) {
                loadModel();
                bool ok = clump && modelTextures && modelWheels && !fingerprintNow.empty();
                if (!ok)
                    smokeFailures++;
                std::printf("Preview %s: %s\n", currentSection().c_str(), ok ? "PASS" : "FAIL");
                break;
            }
        }
        if (smokeIndex >= total) {
            std::printf("Preview catalogue validation: failures=%d\n", smokeFailures);
            editorQuit = true;
        }
    } else if (smokeFrames && ++smokeCount >= smokeFrames) {
        editorQuit = true;
    }
}
