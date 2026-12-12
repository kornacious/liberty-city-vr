#include "EditorState.h"

const char *node(rw::Frame *f) {
    return (const char *)f + nodeOffset;
}
void *nodeCtor(void *o, rw::int32 off, rw::int32) {
    *((char *)o + off) = 0;
    return o;
}
void *nodeCopy(void *d, void *s, rw::int32 off, rw::int32) {
    std::memcpy((char *)d + off, (char *)s + off, 64);
    return d;
}
rw::Stream *nodeRead(rw::Stream *s, rw::int32 n, void *o, rw::int32 off, rw::int32) {
    if (n < 0)
        return nullptr;
    int take = std::min(n, 63);
    s->read8((char *)o + off, take);
    *((char *)o + off + take) = 0;
    if (n > take)
        s->seek(n - take);
    return s;
}
Vec vec(rw::V3d v) {
    return Vec(v.x, v.y, v.z);
}
rw::V3d rwv(Vec v) {
    return rw::makeV3d(v.x, v.y, v.z);
}
rw::Texture *textureFind(const char *name) {
    for (auto i = dictionaries.rbegin(); i != dictionaries.rend(); ++i) {
        auto t = (*i)->find(name);
        if (t)
            return t;
    }
    return genericDictionaries[set] ? genericDictionaries[set]->find(name) : nullptr;
}
void clearModel() {
    modelTextures = false;
    modelWheels = true;
    if (clump) {
        world->removeClump(clump);
        clump->destroy();
        clump = nullptr;
    }
    for (auto c : wheelClumps)
        c->destroy();
    wheelClumps.clear();
    rw::TexDictionary::setCurrent(nullptr);
    for (auto d : dictionaries)
        d->destroy();
    dictionaries.clear();
}
rw::TexDictionary *loadTxd(std::vector<uint8_t> b) {
    if (b.empty())
        return nullptr;
    rw::StreamMemory stream;
    stream.open(b.data(), (rw::uint32)b.size());
    if (!rw::findChunk(&stream, rw::ID_TEXDICTIONARY, nullptr, nullptr))
        return nullptr;
    auto d = rw::TexDictionary::streamRead(&stream);
    if (!d)
        return nullptr;
    FORLIST(link, d->textures) {
        auto t = rw::Texture::fromDict(link);
        if (t->raster)
            t->raster = rw::Raster::convertTexToCurrentPlatform(t->raster);
        t->setFilter(rw::Texture::LINEARMIPLINEAR);
    }
    dictionaries.push_back(d);
    return d;
}
rw::Clump *loadDff(std::vector<uint8_t> &b) {
    if (b.empty())
        return nullptr;
    rw::StreamMemory stream;
    stream.open(b.data(), (rw::uint32)b.size());
    if (!rw::findChunk(&stream, rw::ID_CLUMP, nullptr, nullptr))
        return nullptr;
    return rw::Clump::streamRead(&stream);
}
rw::Frame *findFrame(rw::Frame *f, const std::string &name) {
    if (lower(node(f)) == name)
        return f;
    for (auto c = f->child; c; c = c->next) {
        auto r = findFrame(c, name);
        if (r)
            return r;
    }
    return nullptr;
}
Values values(bool gamePreview) {
    if (selected < 0)
        return {};
    auto &v = assets.vehicles[selected];
    auto result = legacy.resolve(set, v);
    VehicleMirrors::addDefaults(result, set, v.id);
    radioLegacy.radio(v.id, result, radioDefaults);
    auto name = section(set, v.id);
    if (!layer || (gamePreview && effectivePreview))
        result = VehiclePlacement::resolve(store, set, v.id, result);
    // Template authoring previews the template without personal overrides.
    else
        for (auto &f : result) {
            float value = f.second;
            if (store.templates.get(name, f.first, value) || store.bundled.get(name, f.first, value))
                f.second = value;
        }
    float linked;
    bool explicitAnchor = ((!layer || (gamePreview && effectivePreview)) &&
                           store.personal.get(name, "DashFollowWheel", linked)) ||
                          store.templates.get(name, "DashFollowWheel", linked) ||
                          store.bundled.get(name, "DashFollowWheel", linked);
    if (!explicitAnchor && legacy.entries.empty()) {
        auto frame = dashboard(wheel(seat, v.boat(), result), result);
        auto angles = relativeAngles(frame, Basis());
        result["DashFollowWheel"] = 0;
        result["DashX"] = frame.position.x * 100;
        result["DashY"] = frame.position.y * 100;
        result["DashZ"] = frame.position.z * 100;
        result["DashPitch"] = angles.x;
        result["DashYaw"] = angles.y;
        result["DashRoll"] = angles.z;
    }
    return result;
}
void remember() {
    history.capture(*editing, reviews);
    dirty = true;
}
std::string currentSection() {
    return selected < 0 ? "" : section(set, assets.vehicles[selected].id);
}
void setValue(const std::string &key, float value) {
    float lo, hi;
    if (!limits(key, lo, hi))
        return;
    float linked;
    bool explicitAnchor = (!layer && store.personal.get(currentSection(), "DashFollowWheel", linked)) ||
                          store.templates.get(currentSection(), "DashFollowWheel", linked) ||
                          store.bundled.get(currentSection(), "DashFollowWheel", linked);
    Values before;
    if (!explicitAnchor && legacy.entries.empty() && selected >= 0)
        before = values();
    auto &entry = editing->entries[currentSection()];
    if (!before.empty()) {
        const char *fields[] = {"DashFollowWheel", "DashX",   "DashY",   "DashZ",
                                "DashPitch",       "DashYaw", "DashRoll"};
        for (auto field : fields)
            entry[field] = before[field];
    }
    entry[key] = std::max(lo, std::min(hi, value));
    reviews.erase(currentSection());
}
void driver() {
    if (selected < 0)
        return;
    auto &v = assets.vehicles[selected];
    auto p = values(true);
    eye = seat;
    if (!v.boat())
        eye.x = -eye.x;
    eye.y += .12f + p["SeatDistance"] * .01f;
    eye.z += eyeAboveSeat + p["SeatHeight"] * .01f;
    yaw = pitch = 0;
    orbit = false;
    cameraInitialized = true;
}
void loadModel() {
    clearModel();
    fingerprintNow.clear();
    if (selected < 0)
        return;
    auto &v = assets.vehicles[selected];
    try {
        int source = 0, txSource = 0;
        auto dff = assets.read(set, v.name + ".dff", &source),
             txd = assets.read(set, v.txd + ".txd", &txSource);
        std::vector<std::vector<uint8_t>> hashes = {dff, txd};
        if (!genericDictionaries[set]) {
            auto generic = assets.read(set, "generic.txd");
            auto misc = assets.read(set, "misc.txd");
            genericHashes[set] = editor::fingerprint({generic, misc});
            genericDictionaries[set] = loadTxd(generic);
            if (genericDictionaries[set])
                dictionaries.pop_back();
            // default.dat merges MISC.TXD into the shared game dictionary;
            // it contains the stock tyre and rim textures used by both profiles.
            if (auto shared = loadTxd(misc)) {
                dictionaries.pop_back();
                if (!genericDictionaries[set])
                    genericDictionaries[set] = shared;
                else {
                    std::vector<rw::Texture *> textures;
                    FORLIST(link, shared->textures)
                        textures.push_back(rw::Texture::fromDict(link));
                    for (auto texture : textures)
                        if (!genericDictionaries[set]->find(texture->name))
                            genericDictionaries[set]->add(texture);
                    shared->destroy();
                }
            }
        }
        modelTextures = loadTxd(txd) != nullptr;
        clump = loadDff(dff);
        if (!clump) {
            message = "Vehicle model is missing or unsupported.";
            return;
        }
        world->addClump(clump);
        auto front = findFrame(clump->getFrame(), "ped_frontseat");
        if (!front) {
            message = "Vehicle has no driver seat marker; calibration is disabled.";
            return;
        }
        seat = vec(front->getLTM()->pos);
        auto colours = assets.vehicleColors.find(v.name);
        FORLIST(link, clump->atomics) {
            auto a = rw::Atomic::fromClump(link);
            if (!a->geometry)
                continue;
            auto &mats = a->geometry->matList;
            for (int i = 0; i < mats.numMaterials; i++) {
                auto m = mats.materials[i];
                int channel = -1;
                if (m->color.red == 0x3c && m->color.green == 0xff && m->color.blue == 0)
                    channel = 0;
                if (m->color.red == 0xff && m->color.green == 0 && m->color.blue == 0xaf)
                    channel = 1;
                if (channel >= 0) {
                    int index = colours == assets.vehicleColors.end() ? 0
                                : channel                             ? colours->second.second
                                                                      : colours->second.first;
                    auto c = index >= 0 && index < (int)assets.colors.size()
                                 ? assets.colors[index]
                                 : std::array<int, 3>{220, 220, 220};
                    m->color.red = (rw::uint8)c[0];
                    m->color.green = (rw::uint8)c[1];
                    m->color.blue = (rw::uint8)c[2];
                }
            }
        }
        // GTA III classic cars share wheel models, attached to six wheel dummies.
        auto obj = assets.objects.find(v.wheel);
        if (v.type == "car" && obj != assets.objects.end()) {
            auto wheelAssets = assets.wheelData(set, v.wheel);
            auto &wb = wheelAssets.first, &wt = wheelAssets.second;
            hashes.push_back(wb);
            hashes.push_back(wt);
            loadTxd(wt);
            const char *dummies[] = {"wheel_rf_dummy", "wheel_rb_dummy", "wheel_rm_dummy",
                                     "wheel_lf_dummy", "wheel_lb_dummy", "wheel_lm_dummy"};
            for (auto name : dummies) {
                auto frame = findFrame(clump->getFrame(), name);
                if (!frame || frame->objectList.count())
                    continue;
                auto w = loadDff(wb);
                if (!w) {
                    modelWheels = false;
                    continue;
                }
                auto link = w->atomics.link.next;
                while (link != w->atomics.end()) {
                    auto a = rw::Atomic::fromClump(link);
                    link = link->next;
                    std::string name = lower(node(a->getFrame()));
                    const std::string &wanted = obj->second.first;
                    if (name != wanted && name != wanted + "_l0" && name != wanted + "_hi") {
                        w->removeAtomic(a);
                        a->destroy();
                    } else {
                        if (a->geometry) {
                            const auto &materials = a->geometry->matList;
                            for (int i = 0; i < materials.numMaterials; ++i) {
                                auto texture = materials.materials[i]->texture;
                                if (texture && (!texture->raster || texture->raster->width == 0 ||
                                                texture->raster->height == 0))
                                    modelWheels = false;
                            }
                        }
                        // The production loader detaches each wheel atomic
                        // from the container hierarchy before instancing it.
                        auto frame = rw::Frame::create();
                        w->getFrame()->addChild(frame);
                        a->setFrame(frame);
                    }
                }
                if (!w->countAtomics()) {
                    modelWheels = false;
                    w->destroy();
                    continue;
                }
                wheelClumps.push_back(w);
                rw::Matrix m = *frame->getLTM();
                rw::V3d scale = rw::makeV3d(v.wheelScale, v.wheelScale, v.wheelScale);
                m.scale(&scale, rw::COMBINEPRECONCAT);
                w->getFrame()->transform(&m, rw::COMBINEREPLACE);
                FORLIST(link, w->atomics) {
                    auto a = rw::Atomic::fromClump(link);
                    if (a->getFrame() != w->getFrame()) {
                        a->getFrame()->matrix.setIdentity();
                        a->getFrame()->updateObjects();
                    }
                }
            }
        }
        fingerprintNow = editor::fingerprint(hashes) + genericHashes[set];
        if (!cameraInitialized || autoResetCamera)
            driver();
        message = std::string("Geometry: ") + editor::modelSetName(source) +
                  "; textures: " + editor::modelSetName(txSource);
        if (set && source == 0)
            message += " (Classic geometry fallback)";
        if (!modelTextures)
            message += "; vehicle textures are missing or unsupported";
        if (!modelWheels)
            message += "; shared wheel geometry is missing or unsupported";
    } catch (const std::exception &e) {
        message = e.what();
    }
}
void checkReviews() {
    if (assets.vehicles.empty())
        return;
    std::string generics[3];
    for (auto it = reviews.begin(); it != reviews.end();) {
        const std::string &s = it->first;
        int selectedSet = s.substr(0, s.find(':')) == "xbox"     ? 2
                          : s.substr(0, s.find(':')) == "modern" ? 1
                                                                 : 0;
        int id = std::atoi(s.c_str() + s.find(':') + 1);
        auto car = std::find_if(assets.vehicles.begin(), assets.vehicles.end(),
                                [&](const Vehicle &v) { return v.id == id; });
        std::string hash;
        if (car != assets.vehicles.end() && assets.available[selectedSet]) {
            std::vector<std::vector<uint8_t>> parts = {assets.read(selectedSet, car->name + ".dff"),
                                                       assets.read(selectedSet, car->txd + ".txd")};
            auto obj = assets.objects.find(car->wheel);
            if (car->type == "car" && obj != assets.objects.end()) {
                auto wheels = assets.wheelData(selectedSet, car->wheel);
                parts.push_back(std::move(wheels.first));
                parts.push_back(std::move(wheels.second));
            }
            if (generics[selectedSet].empty())
                generics[selectedSet] = editor::fingerprint({assets.read(selectedSet, "generic.txd"),
                                                          assets.read(selectedSet, "misc.txd")});
            hash = editor::fingerprint(parts) + generics[selectedSet];
        }
        if (hash != it->second) {
            staleReviews.insert(s);
            it = reviews.erase(it);
            dirty = true;
        } else
            ++it;
    }
}
void readReviews() {
    reviews.clear();
    staleReviews.clear();
    std::ifstream in(targetWorkspace(transferTarget) / "vehicle_placements.review.txt");
    std::string a, b;
    while (in >> a >> b)
        if (validSection(a))
            reviews[a] = b;
    checkReviews();
}
bool saveReviews() {
    auto path = targetWorkspace(transferTarget) / "vehicle_placements.review.txt";
    auto temporary = path;
    temporary += ".tmp";
    auto backup = path;
    backup += ".bak";
    std::ofstream out(temporary);
    for (auto &v : reviews)
        out << v.first << ' ' << v.second << '\n';
    out.close();
    if (!out)
        return false;
    std::error_code error;
    bool existing = fs::exists(path, error);
    if (error)
        return false;
    if (existing) {
        fs::remove(backup, error);
        error.clear();
        fs::rename(path, backup, error);
        if (error)
            return false;
    }
    fs::rename(temporary, path, error);
    if (error) {
        if (existing) {
            std::error_code ignored;
            fs::rename(backup, path, ignored);
        }
        return false;
    }
    return true;
}
void openWorkspace() {
    if (!*workPath) {
        message = "Choose an editor workspace folder.";
        return;
    }
    try {
        fs::create_directories(workPath);
        fs::create_directories(targetWorkspace(transferTarget));
        Store next;
        std::string error;
        const char *files[] = {"vehicle_placements.bundled.ini", "vehicle_placements.template.ini",
                               "vehicle_placements.personal.ini"};
        Pack *packs[] = {&next.bundled, &next.templates, &next.personal};
        for (int i = 0; i < 3; i++) {
            auto p = (i == 1 ? fs::path(workPath) : targetWorkspace(transferTarget)) / files[i];
            if (fs::exists(p) && !packs[i]->load(p.string(), error))
                throw std::runtime_error(error);
        }
        store = next;
        editing = layer ? &store.templates : &store.personal;
        legacy.load(targetWorkspace(transferTarget) / "vr_settings.ini");
        radioLegacy.load(targetWorkspace(transferTarget) / "radio_board.ini");
        radioDefaults.load(targetWorkspace(transferTarget) / "radio_board_defaults.ini");
        dirty = false;
        readReviews();
        history.clear();
        message = "Workspace loaded. Legacy Classic/Modern settings are shared fallbacks.";
    } catch (const std::exception &e) {
        message = e.what();
    }
}
bool save() {
    if (!*workPath) {
        message = "Choose a workspace first.";
        return false;
    }
    std::string error;
    std::error_code directoryError;
    fs::create_directories(targetWorkspace(transferTarget), directoryError);
    if(directoryError) { message="Cannot create target configuration workspace."; return false; }
    if (!store.personal.save((targetWorkspace(transferTarget) / "vehicle_placements.personal.ini").string(), error) ||
        !store.templates.save((fs::path(workPath) / "vehicle_placements.template.ini").string(),
                              error)) {
        message = error;
        return false;
    }
    if (!saveReviews()) {
        message = "Placement packs saved, but review metadata could not be saved.";
        return false;
    }
    dirty = false;
    message =
        "Saved. Template pack can also be distributed as release defaults (rename to .bundled.ini).";
    return true;
}
