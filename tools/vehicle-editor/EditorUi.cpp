#include "EditorState.h"

std::string status(int s, const Vehicle &car) {
    auto name = section(s, car.id);
    if (!car.supported())
        return "unsupported";
    if (!assets.available[s])
        return "missing set";
    if (assets.archives[s].index.count(car.name + ".dff") == 0 &&
        (assets.managed || assets.archives[0].index.count(car.name + ".dff") == 0))
        return "missing";
    if (staleReviews.count(name))
        return "asset changed";
    if (reviews.count(name)) {
        if (name == currentSection() && !fingerprintNow.empty() && reviews[name] != fingerprintNow)
            return "asset changed";
        return "reviewed";
    }
    auto personal = store.personal.entries.find(name), templates = store.templates.entries.find(name);
    if ((personal != store.personal.entries.end() && !personal->second.empty()) ||
        (templates != store.templates.entries.end() && !templates->second.empty()))
        return "edited";
    return "inherited";
}
void editField(const char *key, const char *label, Values &v) {
    float f = v[key], lo, hi;
    if (!limits(key, lo, hi))
        return;
    ImGui::PushID(key);
    int source = 0;
    if (!layer)
        store.value(set, assets.vehicles[selected].id, key, 0, &source);
    else {
        float ignored;
        if (store.templates.get(currentSection(), key, ignored))
            source = 2;
        else if (store.bundled.get(currentSection(), key, ignored))
            source = 1;
    }
    bool changed = ImGui::SliderFloat(label, &f, lo, hi, "%.2f");
    ImGui::SameLine();
    ImGui::PushItemWidth(72);
    changed = ImGui::InputFloat("##value", &f, 0, 0, 2) || changed;
    ImGui::PopItemWidth();
    if (changed) {
        remember();
        setValue(key, f);
        v[key] = f;
    }
    ImGui::SameLine();
    const char *sources[] = {"legacy", "bundled", "template", "personal"};
    ImGui::TextDisabled("%s", source == 0 && std::strncmp(key, "Mirror", 6) == 0 ? "factory" : sources[source]);
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset")) {
        remember();
        editing->entries[currentSection()].erase(key);
        reviews.erase(currentSection());
    }
    ImGui::PopID();
}
void transformFields(const std::string &prefix, Values &v, bool size) {
    const char *suffix[] = {"X", "Y", "Z", "Pitch", "Yaw", "Roll"};
    for (auto a : suffix)
        editField((prefix + a).c_str(), a, v);
    if (size)
        editField((prefix + "Size").c_str(), "Size %", v);
}
void device(const std::string &action, bool automatic) {
    if (deviceTask.valid()) {
        message = "A device operation is already running.";
        return;
    }
    if (!*workPath) {
        message = "Choose a workspace first.";
        return;
    }
    if ((action == "deploy" || action == "preview") && !save())
        return;
    std::vector<std::string> args = {
        managerPath, "--vehicle-bridge", action, "--workspace", fs::absolute(workPath).string(),
        "--adb",    adbPath};
    if(transferTarget) {
        args.insert(args.end(), {"--target", "pcvr"});
        if(*pcvrData) args.insert(args.end(), {"--pcvr-data", pcvrData});
        if(*pcvrUser) args.insert(args.end(), {"--pcvr-user", pcvrUser});
    }
    if(action=="import" && importSharedTemplate) args.push_back("--import-template");
    if (deviceIndex && !transferTarget) {
        args.push_back("--device-index");
        args.push_back(std::to_string(deviceIndex));
    }
    if (action == "deploy" || action == "preview") {
        args.push_back("--kind");
        args.push_back(layer ? "template" : "personal");
        args.push_back("--pack");
        args.push_back((fs::absolute(layer ? fs::path(workPath) : targetWorkspace(transferTarget)) /
                        (layer ? "vehicle_placements.template.ini" : "vehicle_placements.personal.ini"))
                           .string());
        std::string sections;
        for (auto &s : (automatic ? std::set<std::string>() : selection)) {
            if (!sections.empty())
                sections += ",";
            sections += s;
        }
        if (sections.empty())
            sections = currentSection();
        if (sections.empty()) {
            message = "Select an entry to transfer.";
            return;
        }
        args.push_back("--sections");
        args.push_back(sections);
        if (conflictPreference) {
            args.push_back("--prefer");
            args.push_back(conflictPreference == 1 ? "local" : "remote");
        }
    }
    if (action == "deploy")
        args.push_back("--live");
    taskIsLive = automatic;
    if (automatic)
        liveStatus = "Uploading current entry...";
    message = "Local device operation running...";
    deviceTask =
        std::async(std::launch::async, [args, action] { return action + "\n" + editor::process(args); });
}

void ui() {
    if (deviceTask.valid() &&
        deviceTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto result = deviceTask.get();
        if (result.find("import\nImported") == 0)
            openWorkspace();
        deviceOutput = result;
        if (taskIsLive) {
            bool success = result.find("Transfer complete.") != std::string::npos;
            liveStatus = success ? (result.find("Live reload acknowledged") != std::string::npos
                                        ? "Live reload acknowledged by game."
                                        : "Pack saved; game is closed.")
                                 : "Stopped; see transfer error.";
            if (!success)
                liveSync = false;
        }
        showDeviceOutput = !taskIsLive || !liveSync;
        taskIsLive = false;
        message = "Device helper finished. See the transfer preview for changes or errors.";
    }
    ImGui::SetNextWindowPos(ImVec2(8, 8), ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(390, 680), ImGuiCond_Once);
    ImGui::Begin("Vehicles and files");
    ImGui::InputText("GTA III folder", gamePath, sizeof(gamePath));
    if (ImGui::Button("Read local game assets")) {
        try {
            Assets next;
            next.open(resolveEditorPath(gamePath));
            if (!next.available[set] && next.available[set == 0 ? 2 : 0]) set = set == 0 ? 2 : 0;
            clearModel();
            for (int i = 0; i < 3; i++) {
                if (genericDictionaries[i])
                    genericDictionaries[i]->destroy();
                genericDictionaries[i] = nullptr;
                genericHashes[i].clear();
            }
            assets = std::move(next);
            auto first = std::find_if(assets.vehicles.begin(), assets.vehicles.end(),
                                      [](const Vehicle &v) { return v.supported(); });
            selected = first == assets.vehicles.end() ? 0 : (int)(first - assets.vehicles.begin());
            loadModel();
            checkReviews();
            history.clear();
        } catch (const std::exception &e) {
            message = e.what();
        }
    }
    ImGui::InputText("Workspace folder", workPath, sizeof(workPath));
    if (ImGui::Button("Open workspace")) {
        if (dirty)
            ImGui::OpenPopup("Discard workspace changes?");
        else
            openWorkspace();
    }
    if (ImGui::BeginPopupModal("Discard workspace changes?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Unsaved edits will be replaced.");
        if (ImGui::Button("Discard and open")) {
            openWorkspace();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(dirty ? "Save *" : "Save"))
        save();
    if (ImGui::CollapsingHeader("Import a local settings or placement file")) {
        ImGui::InputText("File path", importPath, sizeof(importPath));
        if (ImGui::Button("Import placement pack")) {
            Pack incoming;
            std::string error;
            if (incoming.load(importPath, error)) {
                remember();
                *editing = incoming;
                reviews.clear();
                message = "Imported pack into the active edit layer. Undo restores the previous layer.";
            } else
                message = error;
        }
        ImGui::SameLine();
        if (ImGui::Button("Import legacy INI")) {
            try {
                if (!*workPath || !fs::exists(importPath))
                    throw std::runtime_error("Choose an existing legacy INI and a workspace.");
                auto sourceName = lower(fs::path(importPath).filename().string());
                auto destination =
                    fs::absolute(targetWorkspace(transferTarget) / (sourceName == "radio_board.ini" ||
                                                               sourceName == "radio_board_defaults.ini"
                                                           ? sourceName
                                                           : "vr_settings.ini"));
                auto source = fs::absolute(importPath);
                if (source != destination) {
                    if (fs::exists(destination))
                        fs::copy_file(destination, destination.string() + ".before-import",
                                      fs::copy_options::overwrite_existing);
                    fs::copy_file(source, destination, fs::copy_options::overwrite_existing);
                }
                legacy.load(targetWorkspace(transferTarget) / "vr_settings.ini");
                radioLegacy.load(targetWorkspace(transferTarget) / "radio_board.ini");
                radioDefaults.load(targetWorkspace(transferTarget) / "radio_board_defaults.ini");
                reviews.clear();
                history.clear();
                dirty = true;
                message = "Imported legacy fallbacks; Classic and Modern legacy values remain shared.";
            } catch (const std::exception &) {
                message = "Cannot import legacy INI; check the source file and workspace.";
            }
        }
    }
    const char *layers[] = {"Personal overrides", "Template / release defaults"};
    if (ImGui::Combo("Edit layer", &layer, layers, 2)) {
        editing = layer ? &store.templates : &store.personal;
        history.clear();
    }
    if (ImGui::Button("Undo") && history.undo(*editing, reviews))
        dirty = true;
    ImGui::SameLine();
    if (ImGui::Button("Redo") && history.redo(*editing, reviews))
        dirty = true;
    const char *sets[] = {assets.available[0] ? "Classic" : "Classic (not installed)",
        assets.available[2] ? "Original Xbox" : "Original Xbox (not installed)"};
    int visibleSet = set == 0 ? 0 : 1;
    if (ImGui::Combo("Modelset", &visibleSet, sets, 2)) {
        set = editor::visibleModelSets[visibleSet];
        loadModel();
    }
    ImGui::InputText("Search", search, sizeof(search));
    if (ImGui::Button("Next unreviewed")) {
        bool found = false;
        for (size_t step = 1; step <= assets.vehicles.size() * 2; step++) {
            int index = (std::max(0, selected) + (set == 0 ? 0 : 1) * (int)assets.vehicles.size() + (int)step) %
                        ((int)assets.vehicles.size() * 2);
            int s = editor::visibleModelSets[index / (int)assets.vehicles.size()],
                i = index % (int)assets.vehicles.size();
            if (assets.vehicles[i].supported() && assets.available[s] &&
                !reviews.count(section(s, assets.vehicles[i].id))) {
                set = s;
                selected = i;
                loadModel();
                found = true;
                break;
            }
        }
        if (!found)
            message = "All available supported entries have been reviewed.";
    }
    if (selected >= 0 && !fingerprintNow.empty() && assets.available[set] &&
        assets.vehicles[selected].supported()) {
        ImGui::SameLine();
        if (ImGui::Button("Mark reviewed")) {
            reviews[currentSection()] = fingerprintNow;
            staleReviews.erase(currentSection());
            dirty = true;
        }
    }
    ImGui::TextWrapped("Checklist is per modelset. Tick entries for paste or deployment. Asset "
                       "fingerprints are checked when opening the workspace/game.");
    ImGui::BeginChild("Catalogue", ImVec2(0, 220), true);
    for (size_t i = 0; i < assets.vehicles.size(); i++) {
        auto &car = assets.vehicles[i];
        if (lower(car.name).find(lower(search)) == std::string::npos)
            continue;
        ImGui::PushID((int)i);
        std::string s = section(set, car.id);
        bool checked = selection.count(s) != 0;
        if (ImGui::Checkbox("##select", &checked)) {
            if (checked)
                selection.insert(s);
            else
                selection.erase(s);
        }
        ImGui::SameLine();
        std::string label = car.name + " [" + std::to_string(car.id) + "]  " + status(set, car);
        if (ImGui::Selectable(label.c_str(), selected == (int)i)) {
            selected = (int)i;
            loadModel();
            if (reviews.count(s) && reviews[s] != fingerprintNow) {
                reviews.erase(s);
                dirty = true;
                message += "; geometry/textures changed: review required.";
            }
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (ImGui::Button("Copy placement") && selected >= 0)
        clipboard = values();
    ImGui::SameLine();
    if (ImGui::Button("Paste to ticked") && !clipboard.empty()) {
        remember();
        for (auto &s : selection) {
            editing->entries[s] = clipboard;
            reviews.erase(s);
        }
        if (selection.empty())
            editing->entries[currentSection()] = clipboard;
    }
    if (ImGui::Button("Reset current entry to lower layer") && selected >= 0) {
        remember();
        editing->entries.erase(currentSection());
        reviews.erase(currentSection());
    }
    ImGui::TextWrapped("%s", message.c_str());
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2(970, 8), ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(460, 760), ImGuiCond_Once);
    ImGui::Begin("Placement");
    if (selected >= 0 && clump && !fingerprintNow.empty() && assets.available[set] &&
        assets.vehicles[selected].supported()) {
        if (layer && store.personal.entries.count(currentSection()) &&
            !store.personal.entries.at(currentSection()).empty()) {
            ImGui::TextWrapped(
                "Personal overrides take priority over this template in the game. The effective preview "
                "includes them; template fields below show the authored layer.");
            if (ImGui::Button("Clear personal overrides and edit personal layer")) {
                history.clear();
                layer = 0;
                editing = &store.personal;
                remember();
                editing->entries.erase(currentSection());
                reviews.erase(currentSection());
            }
        }
        ImGui::Checkbox("Preview effective game values", &effectivePreview);
        auto v = values();
        const char *elements[] = {"Virtual wheel", "Dashboard group",     "Map", "Status", "Clock",
                                  "Ammo", "Radio / music player", "Speedometer",
                                  VehicleMirrors::names[0], VehicleMirrors::names[1], VehicleMirrors::names[2]};
        ImGui::Combo("Element", &element, elements, IM_ARRAYSIZE(elements));
        const char *operations[] = {"Move gizmo", "Rotate gizmo"};
        ImGui::Combo("Gizmo", &operation, operations, 2);
        ImGui::PushItemWidth(160);
        if (element == 0) {
            transformFields("Wheel", v, false);
            editField("WheelRadius", "Radius cm", v);
            bool visible = v["WheelVisible"] != 0;
            if (ImGui::Checkbox("Wheel visible in game", &visible)) {
                remember();
                setValue("WheelVisible", visible ? 1 : 0);
            }
        } else if (element == 1) {
            bool linked = v["DashFollowWheel"] != 0;
            if (ImGui::Checkbox("Follow neutral wheel", &linked)) {
                remember();
                auto w = wheel(seat, assets.vehicles[selected].boat(), v);
                auto d = dashboard(w, v);
                Basis parent = linked ? w : Basis();
                Vec delta = d.position - parent.position;
                auto angles = relativeAngles(d, parent);
                setValue("DashFollowWheel", linked ? 1 : 0);
                setValue("DashX", dot(delta, parent.right) * 100);
                setValue("DashY", dot(delta, parent.forward) * 100);
                setValue("DashZ", dot(delta, parent.up) * 100);
                setValue("DashPitch", angles.x);
                setValue("DashYaw", angles.y);
                setValue("DashRoll", angles.z);
                v = values();
            }
            transformFields("Dash", v, true);
        } else if (element >= 8) {
            const int mirror = element - 8;
            const auto enabledKey = VehicleMirrors::key(mirror, 0);
            bool enabled = v.at(enabledKey) != 0.0f;
            if (ImGui::Checkbox("Enabled in first-person driving", &enabled)) {
                remember();
                setValue(enabledKey, enabled ? 1 : 0);
            }
            const char *mirrorLabels[] = {"Right offset (cm)", "Forward offset (cm)", "Up offset (cm)",
                "Pitch", "Yaw", "Roll", "Width (cm)", "Height (cm)"};
            for (int field = 1; field < 9; field++)
                editField(VehicleMirrors::key(mirror, field).c_str(), mirrorLabels[field-1], v);
            if (ImGui::CollapsingHeader("Reflection aim and quality")) {
                using namespace VehicleMirrors;
                for (int field = AimPitch; field <= DrawDistance; field++)
                    editField(key(mirror, field).c_str(), field == DrawDistance ? "Draw distance (m)" : labels[field], v);
                int resolution = int(std::lround(v.at(key(mirror, Resolution))));
                if (ImGui::Combo("Resolution", &resolution, resolutionNames, IM_ARRAYSIZE(resolutionNames))) {
                    remember();
                    setValue(key(mirror, Resolution), (float)resolution);
                }
                int interval = int(std::lround(v.at(key(mirror, UpdateInterval))))-1;
                const char *rates[] = {"Every frame", "Every 2 frames", "Every 3 frames", "Every 4 frames",
                    "Every 5 frames", "Every 6 frames"};
                if (ImGui::Combo("Update rate", &interval, rates, IM_ARRAYSIZE(rates))) {
                    remember();
                    setValue(key(mirror, UpdateInterval), float(interval+1));
                }
            }
            if (ImGui::Button("Reset this mirror")) {
                remember();
                for (int field = 0; field < VehicleMirrors::FieldCount; field++)
                    editing->entries[currentSection()].erase(VehicleMirrors::key(mirror, field));
                reviews.erase(currentSection());
            }
            if (mirrorPick == mirror) {
                ImGui::TextWrapped("Click the mirror face in the viewport.");
                if (ImGui::Button("Cancel picking")) mirrorPick = -1;
            } else if (ImGui::Button("Fit to mesh face")) {
                mirrorPick = mirror;
                mirrorPickModel = selected;
                mirrorPickSet = set;
            }
            if (VehicleMirrors::findFit(set, assets.vehicles[selected].id, mirror))
                ImGui::TextWrapped("Factory fit from the model. Move and rotate relative to the fitted face.");
            else
                ImGui::TextWrapped("No reviewed fit for this mirror. Enable and position it to create a placement.");
        } else
            transformFields(element == 6 ? "Radio" : element == 7 ? "Speedometer" : panelName(element - 2), v, true);
        if (element == 7) {
            ImGui::TextWrapped("Bottom-centre pivot. Both styles share this dashboard-relative placement.");
            ImGui::Checkbox("Preview analog speedometer", &speedometerAnalog);
            ImGui::Checkbox("Preview KM/h", &speedometerMetric);
            ImGui::SliderFloat("Preview speed (km/h)", &speedometerPreviewKmh, 0, 360);
            ImGui::TextWrapped("Preview controls are editor preferences; select style and units in the game Vehicles menu.");
        }
        if (ImGui::Button("Create fixed dashboard at wheel")) {
            remember();
            auto w = wheel(seat, assets.vehicles[selected].boat(), v);
            setValue("DashFollowWheel", 0);
            setValue("DashX", w.position.x * 100);
            setValue("DashY", w.position.y * 100);
            setValue("DashZ", w.position.z * 100);
            setValue("DashPitch", v["WheelPitch"]);
            setValue("DashYaw", v["WheelYaw"]);
            setValue("DashRoll", v["WheelRoll"]);
        }
        ImGui::Separator();
        editField("SeatHeight", "Seat height cm", v);
        editField("SeatDistance", "Seat distance cm", v);
        editField("DefaultSeatHeight", "Default height cm", v);
        editField("DefaultSeatDistance", "Default distance cm", v);
        ImGui::PopItemWidth();
    } else
        ImGui::TextWrapped("Choose a supported car or boat from a locally installed modelset with a "
                           "driver seat marker.");
    if (ImGui::Button("Driver view"))
        driver();
    ImGui::SameLine();
    if (ImGui::Button("Exterior")) {
        eye = Vec(-5, -6, 3);
        yaw = .7f;
        pitch = -.2f;
        orbit = true;
    }
    ImGui::Checkbox("Auto reset camera on vehicle / modelset change", &autoResetCamera);
    ImGui::Checkbox("Orbit around vehicle", &orbit);
    ImGui::Checkbox("Invert mouse X", &invertX);
    ImGui::SameLine();
    ImGui::Checkbox("Invert mouse Y", &invertY);
    ImGui::Checkbox("VSync", &vsync);
    if (ImGui::InputInt("FPS cap (0=off)", &fpsLimit))
        fpsLimit = std::max(0, std::min(1000, fpsLimit));
    ImGui::Text("Preview: %.1f FPS", ImGui::GetIO().Framerate);
    ImGui::SliderFloat("Pan sensitivity", &panSensitivity, .1f, 3.f, "%.2fx");
    ImGui::SliderFloat("Look / orbit sensitivity", &rotationSensitivity, .1f, 3.f, "%.2fx");
    ImGui::ColorEdit3("Background", background);
    ImGui::SliderFloat("Field of view", &fov, 35, 115);
    ImGui::SliderFloat("Eye above seat (preview)", &eyeAboveSeat, .3f, 1.f);
    ImGui::TextWrapped(
        "Neutral eye height approximates the seated head animation. Final comfort/reach requires a "
        "headset check. Right drag: look/orbit. Middle drag: pan. Wheel: dolly. WASD: move.");
    ImGui::SliderFloat("Steering preview", &steering, -80, 80);
    if (ImGui::Button("Reset steering"))
        steering = 0;
    if (ImGui::Button("Save application settings"))
        savePreferences(true);
    if (!preferencesError.empty())
        ImGui::TextWrapped("%s", preferencesError.c_str());
    ImGui::Checkbox("Preview HUD", &showHud);
    ImGui::SameLine();
    ImGui::Checkbox("Preview wheel", &showWheel);
    for (int i = 0; i < 6; i++) {
        ImGui::PushID(i);
        std::string label = "Extra " + std::to_string(i + 1);
        ImGui::Checkbox(label.c_str(), &extras[i]);
        if (i % 3 != 2)
            ImGui::SameLine();
        ImGui::PopID();
    }
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2(8, 700), ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(600, 280), ImGuiCond_Once);
    ImGui::Begin("Quest / PCVR placement transfer");
    int nextTarget=transferTarget;
    if(ImGui::Combo("Transfer target", &nextTarget, "Standalone VR (Quest / Pico)\0Windows PCVR\0") && nextTarget!=transferTarget) {
        if(!deviceTask.valid() && (!dirty || save())) {
            transferTarget=nextTarget; liveSync=false; liveObserved.clear(); liveSent.clear(); openWorkspace();
        }
    }
    ImGui::InputText("Manager executable", managerPath, sizeof(managerPath));
    if(transferTarget) {
        ImGui::InputText("PCVR data (blank: manager)", pcvrData, sizeof(pcvrData));
        ImGui::InputText("PCVR user (blank: manager)", pcvrUser, sizeof(pcvrUser));
    } else {
        ImGui::InputText("ADB executable", adbPath, sizeof(adbPath));
        ImGui::InputInt("Device index (0=auto)", &deviceIndex);
    }
    ImGui::Checkbox("Replace shared template during import", &importSharedTemplate);
    ImGui::TextWrapped("Templates are shared; personal overrides and import baselines stay separate for Quest and PCVR.");
    if (ImGui::Button("Check target"))
        device("status");
    if(ImGui::Button("Copy selected personal fields from other target") && layer==0 && !deviceTask.valid()) {
        Pack other; std::string error;
        if(other.load((targetWorkspace(1-transferTarget)/"vehicle_placements.personal.ini").string(),error)) {
            remember(); auto entries=selection; if(entries.empty() && !currentSection().empty())entries.insert(currentSection());
            size_t copied=0;
            for(const auto &entry:entries) if(other.entries.count(entry)) {
                for(const auto &field:other.entries.at(entry))store.personal.entries[entry][field.first]=field.second;
                copied+=other.entries.at(entry).size();
                reviews.erase(entry);
            }
            if(copied)dirty=true;
            message=copied?"Copied selected personal fields into this target workspace; preview before deployment.":"No personal fields found for the selected entries on the other target.";
        } else message=error;
    }
    if(layer!=0)ImGui::TextDisabled("Select Personal overrides to copy personal fields.");
    ImGui::SameLine();
    if (ImGui::Button("Import all placement settings")) {
        if (dirty)
            ImGui::OpenPopup("Import replaces local layers");
        else
            device("import");
    }
    if (ImGui::BeginPopupModal("Import replaces local layers", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Save first or discard current edits before import.");
        if (ImGui::Button("Save then import")) {
            if (save())
                device("import");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    const char *prefs[] = {"Stop on conflict", "Use local conflicting fields",
                           "Keep remote conflicting fields"};
    ImGui::Combo("Conflicts", &conflictPreference, prefs, 3);
    if (ImGui::Button("Preview selected changes"))
        device("preview");
    ImGui::SameLine();
    if (ImGui::Button(layer ? "Install template" : "Install personal overrides"))
        ImGui::OpenPopup("Install placement pack?");
    if (ImGui::BeginPopupModal("Install placement pack?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("The destination is reread, merged and backed up. The updated game reloads "
                           "the pack live; acknowledgement is checked while it runs.");
        if (ImGui::Button("Install selected entries")) {
            device("deploy");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (ImGui::Checkbox("Live sync current entry to target", &liveSync)) {
        liveObserved.clear();
        liveSent.clear();
        liveStatus = liveSync ? "Waiting to synchronize current entry..." : "Disabled";
    }
    ImGui::TextWrapped("Live sync: %s", liveStatus.c_str());
    ImGui::TextWrapped("Import first. Live sync saves and deploys the current entry/layer after a short "
                       "pause. Conflicts or missing game acknowledgement stop synchronization.");
    if (liveSync && selected >= 0 && clump && assets.available[set] &&
        assets.vehicles[selected].supported()) {
        std::string signature = std::to_string(layer) + currentSection() + editing->text();
        auto now = std::chrono::steady_clock::now();
        if (signature != liveObserved) {
            liveObserved = signature;
            liveChangedAt = now;
        }
        if (!deviceTask.valid() && signature != liveSent &&
            now - liveChangedAt > std::chrono::milliseconds(700)) {
            liveSent = signature;
            device("deploy", true);
            if (!deviceTask.valid()) {
                liveSync = false;
                liveStatus = "Stopped: " + message;
            }
        }
    }
    ImGui::TextWrapped("Save exports the selected layer in the workspace. Deployment requires Python 3 "
                       "and ADB. Only configuration files are transferred.");
    ImGui::End();
    if (deviceTask.valid() && !taskIsLive)
        ImGui::OpenPopup("Device operation");
    if (ImGui::BeginPopupModal("Device operation", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!deviceTask.valid())
            ImGui::CloseCurrentPopup();
        else
            ImGui::Text("Working locally with the personal standalone headset...");
        ImGui::EndPopup();
    }
    if (showDeviceOutput) {
        ImGui::SetNextWindowPos(ImVec2(410, 8), ImGuiCond_Once);
        ImGui::SetNextWindowSize(ImVec2(550, 350), ImGuiCond_Once);
        ImGui::Begin("Device transfer preview", &showDeviceOutput);
        ImGui::TextUnformatted(deviceOutput.c_str());
        ImGui::End();
    }
    if (closeRequested) {
        if (dirty)
            ImGui::OpenPopup("Unsaved placements");
        else
            editorQuit = true;
    }
    if (ImGui::BeginPopupModal("Unsaved placements", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Save before closing?");
        if (ImGui::Button("Save and close")) {
            if (save())
                editorQuit = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard"))
            editorQuit = true;
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            closeRequested = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
