#include "Editor.h"
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

namespace vkeng {
using V = glm::vec3;
void Editor::overlay() {
    if (!hud)
        return;
    auto &io = ImGui::GetIO();
    int w = int(io.DisplaySize.x), h = int(io.DisplaySize.y);
    if (w < 1 || h < 1)
        return;
    auto &style = ImGui::GetStyle();
    style.FontScaleMain = std::clamp(float(h) / 850.f, 1.f, 2.f);
    style.WindowRounding = 7;
    style.FrameRounding = 4;
    style.WindowBorderSize = 0;
    style.Colors[ImGuiCol_WindowBg] = {.045f, .063f, .105f, .94f};
    style.Colors[ImGuiCol_Button] = {.10f, .25f, .37f, 1};
    auto *out = ImGui::GetBackgroundDrawList();
    const auto cyan = IM_COL32(75, 218, 247, 255);
    ImGui::SetNextWindowPos({12, 12});
    auto flags =
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings;
    if (play || fly)
        flags |= ImGuiWindowFlags_NoInputs;
    ImGui::Begin("Gallery", nullptr, flags);
    ImGui::TextColored({.3f, .85f, .97f, 1}, "%s   /   %d FPS   /   F1 Help",
                       play  ? "PLAY"
                       : fly ? "FLY"
                             : "EDIT",
                       fps);
    if (play || fly) {
        out->AddLine({w * .5f - 7, h * .5f}, {w * .5f + 7, h * .5f}, cyan, 2);
        out->AddLine({w * .5f, h * .5f - 7}, {w * .5f, h * .5f + 7}, cyan, 2);
        ImGui::TextUnformatted(play ? "E Push    Space Jump    Tab Edit" : "Wheel Speed    Q/E Height");
    } else {
        if (ImGui::Button("Play [Tab]")) {
            togglePlay();
            ImGui::End();
            return;
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Box"))
            spawn(false);
        ImGui::SameLine();
        if (ImGui::Button("+ Ball"))
            spawn(true);
        ImGui::SameLine();
        if (pending.valid())
            ImGui::TextUnformatted("Importing...");
        else if (ImGui::Button("Import..."))
            showImportDialog();
        if (ImGui::Button("Save"))
            key(SDL_SCANCODE_F5, 0);
        ImGui::SameLine();
        if (ImGui::Button("Load"))
            key(SDL_SCANCODE_F9, 0);
        ImGui::SameLine();
        if (ImGui::Button("Undo"))
            restore(undo, redo);
        ImGui::SameLine();
        if (ImGui::Button("Redo"))
            restore(redo, undo);
    }
    if (!play && !fly) {
        ImGui::SameLine();
        if (ImGui::Button("Scene"))
            treeOpen = !treeOpen;
        if (selected)
            inspector();
    }
    if (help) {
        ImGui::SeparatorText("Controls");
        ImGui::TextUnformatted(
            "WASD Move   Shift Run   Q/E Height\nRMB Look   MMB Pan   Wheel Zoom\nLMB Select / orbit   Shift "
            "drag Move\n1-6 Select   F Focus   Home Reset camera\nArrows XZ   PgUp/Dn Y   R Rotate   +/- "
            "Scale\nB Box   N Ball   Del Delete   Backspace Reset\nCtrl I Import   Ctrl D Duplicate   Ctrl N "
            "Empty\nCtrl Z/Y "
            "Undo/redo   F5/F9 Save/load\nH "
            "Hide UI   Esc Back/quit");
    }
    if (noticeTime > 0)
        ImGui::TextUnformatted(notice.c_str());
    ImGui::End();
    if (treeOpen && !play && !fly)
        hierarchy();
}
void Editor::hierarchy() {
    auto size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({size.x - 12, 12}, ImGuiCond_FirstUseEver, {1, 0});
    ImGui::SetNextWindowSize({ImGui::GetFontSize() * 16, std::min(size.y - 24, ImGui::GetFontSize() * 21)},
                             ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Scene", &treeOpen)) {
        ImGui::End();
        return;
    }
    if (ImGui::Button("Empty scene"))
        key(SDL_SCANCODE_N, SDL_KMOD_CTRL);
    ImGui::SameLine();
    if (ImGui::Button("Gallery"))
        key(SDL_SCANCODE_BACKSPACE, 0);
    if (ImGui::Button("+ Group")) {
        checkpoint();
        selected = world.create("Group");
        world.info(selected).layer = std::max(filter, 0);
        sync();
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Camera")) {
        checkpoint();
        selected = world.create("Camera");
        world.info(selected).layer = std::max(filter, 0);
        world.camera(selected) = SceneCamera{};
        if (auto pose = Transform::fromMatrix(glm::inverse(cam.viewMatrix())))
            world.setLocal(selected, *pose);
        sync();
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Sun")) {
        checkpoint();
        selected = world.create("Sun");
        world.info(selected).layer = std::max(filter, 0);
        world.light(selected) = Sun{};
        sync();
    }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderInt("##layers", &filter, -1, 31, filter < 0 ? "All layers" : "Layer %d",
                         ImGuiSliderFlags_AlwaysClamp))
        sync();
    ImGui::SeparatorText("Hierarchy");
    for (auto e : world.entities()) {
        ImGui::PushID(int(e.index));
        const auto &meta = world.info(e);
        float offset = std::min(8u, world.depth(e)) * ImGui::GetFontSize() * .7f;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset);
        if (!shown(e))
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (ImGui::Selectable(meta.name.empty() ? "(unnamed)" : meta.name.c_str(), e == selected))
            selected = e;
        if (!shown(e))
            ImGui::PopStyleColor();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("ID %llu   Layer %d   %s", (unsigned long long)world.id(e), meta.layer,
                              meta.tag.c_str());
        ImGui::PopID();
    }
    ImGui::End();
}
void Editor::inspector() {
    auto e = selected;
    ImGui::PushID(int(e.generation));
    ImGui::SeparatorText("Entity");
    ImGui::PushItemWidth(13 * ImGui::GetFontSize());
    // Take one snapshot when an edit begins, even if a drag spans many frames.
    auto changed = [&](bool edited) {
        if (ImGui::IsItemActivated())
            checkpoint();
        return edited;
    };
    auto props = world.info(e);
    bool dirty = changed(ImGui::InputText("Name", &props.name));
    dirty |= changed(ImGui::InputText("Tag", &props.tag));
    dirty |= changed(ImGui::SliderInt("Layer", &props.layer, 0, 31, "%d", ImGuiSliderFlags_AlwaysClamp));
    dirty |= changed(ImGui::Checkbox("Active", &props.active));
    ImGui::SameLine();
    dirty |= changed(ImGui::Checkbox("Visible", &props.visible));
    if (dirty) {
        world.info(e) = props;
        sync();
    }
    auto parent = world.parent(e);
    if (ImGui::BeginCombo("Parent", parent ? world.info(parent).name.c_str() : "Root")) {
        Entity next = parent;
        if (ImGui::Selectable("Root", !parent))
            next = {};
        for (auto candidate : world.entities()) {
            if (candidate == e)
                continue;
            ImGui::PushID(int(candidate.index));
            if (ImGui::Selectable(world.info(candidate).name.c_str(), candidate == parent))
                next = candidate;
            ImGui::PopID();
        }
        ImGui::EndCombo();
        if (next != parent) {
            auto old = world;
            if (world.reparent(e, next)) {
                remember(std::move(old));
                sync();
            } else
                message("Cycle or non-TRS transform");
        }
    }
    auto t = world.local(e);
    auto angles = glm::degrees(glm::eulerAngles(t.rotation));
    dirty = changed(ImGui::DragFloat3("Local", &t.position.x, .01f));
    if (changed(ImGui::DragFloat3("Degrees", &angles.x, .5f))) {
        t.rotation = glm::quat(glm::radians(angles));
        dirty = true;
    }
    dirty |= changed(ImGui::DragFloat3("Scale", &t.scale.x, .005f, 0, 0, "%.3f"));
    if (dirty) {
        if (!world.setLocal(e, t))
            message("Invalid or zero scale");
        sync();
    }
    if (auto &c = world.camera(e)) {
        float fov = c->fov;
        if (changed(ImGui::SliderFloat("FOV", &fov, 1, 175, "%.1f", ImGuiSliderFlags_AlwaysClamp)))
            c->fov = fov;
        if (ImGui::Button("Use camera view")) {
            const auto &m = world.matrix(e);
            auto back = glm::normalize(V(m[2]));
            cam = Camera(V(m[3]) - back, 1, glm::degrees(std::atan2(back.z, back.x)),
                         glm::degrees(std::asin(glm::clamp(back.y, -.999f, .999f))), fov);
        }
    }
    if (auto &sun = world.light(e)) {
        auto l = *sun;
        bool edit = changed(ImGui::ColorEdit3("Sun", &l.color.x));
        edit |= changed(ImGui::ColorEdit3("Ambient", &l.ambient.x));
        if (edit) {
            *sun = l;
            sync();
        }
    }
    auto *mesh = prototype(e);
    if (mesh && !gallery.colliders.contains(world.model(e).key)) {
        int body = int(world.physics(e).body);
        if (ImGui::Combo("Physics", &body, "None\0Static\0Dynamic\0Bouncy\0")) {
            checkpoint();
            world.physics(e).body = Body(body);
        }
        if (world.parent(e) && body >= int(Body::Dynamic))
            ImGui::TextDisabled("Follows parent during play");
    }
    ImGui::PopItemWidth();
    if (mesh && shown(e)) {
        auto b = mesh->bounds().transformed(world.matrix(e));
        auto size = ImGui::GetIO().DisplaySize;
        auto m = cam.projectionMatrix(size.x / size.y) * cam.viewMatrix();
        glm::vec2 lo(size.x, size.y), hi(0);
        bool front = true;
        for (int i = 0; i < 8; i++) {
            auto q =
                m * glm::vec4(i & 1 ? b.hi.x : b.lo.x, i & 2 ? b.hi.y : b.lo.y, i & 4 ? b.hi.z : b.lo.z, 1);
            if (q.w < .01f) {
                front = false;
                break;
            }
            auto pt = (glm::vec2(q) / q.w + 1.f) * glm::vec2(size.x, size.y) * .5f;
            lo = glm::min(lo, pt);
            hi = glm::max(hi, pt);
        }
        if (front && lo.x < hi.x && lo.y < hi.y)
            ImGui::GetBackgroundDrawList()->AddRect({lo.x, lo.y}, {hi.x, hi.y}, IM_COL32(75, 218, 247, 255),
                                                    5, 0, 1.5f);
    }
    if (ImGui::Button("Focus"))
        key(SDL_SCANCODE_F, 0);
    ImGui::SameLine();
    if (ImGui::Button("Floor"))
        key(SDL_SCANCODE_G, 0);
    ImGui::SameLine();
    if (ImGui::Button("Duplicate"))
        key(SDL_SCANCODE_D, SDL_KMOD_CTRL);
    ImGui::SameLine();
    if (ImGui::Button("Delete"))
        key(SDL_SCANCODE_DELETE, 0);
    ImGui::PopID();
}
} // namespace vkeng
