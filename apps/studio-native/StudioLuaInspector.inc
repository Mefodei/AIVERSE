// Called from StudioSession::dispatch. Context actions inherit the host's play
// guard and the document.changed notification used by other Lua property edits.
const bool write = method == "studio.contextAction";
const auto& context = params["inspector"];
const auto& ids = context["ids"];
const auto selected = selectedObjectIds();
if (ws_.project.dir.empty() || !sameDocumentScope(context["scope"], graphDocumentScope()) ||
    !ids.isArray() || ids.size() != selected.size() || selected.empty())
    throw std::runtime_error("Inspector document or selection changed");
for (size_t i = 0; i < selected.size(); ++i)
    if (ids[i].str() != selected[i]) throw std::runtime_error("Inspector selection changed");
if (write && (params.getBool("playing") || stroking_))
    throw std::runtime_error("Finish play or the active Scene stroke before editing");

Json out = Json::object();
out.set("exists", Json::fromBool(false));
out.set("path", str("editor/inspectors"));
out.set("command", Json());
const int primary = studioMapEntityIndex(selected.back(), ws_.map);
StudioLuaInspector inspector;
auto& entities = ws_.map.data.entities;
if (primary >= 0) {
    namespace fs = std::filesystem;
    if (inspectorProject_.empty() || inspectorLifetime_ != ws_.projectLifetime() ||
        fs::canonical(ws_.project.dir) != inspectorProject_)
        throw std::runtime_error("Open the inspector project through Studio first");
    const auto& entity = entities[size_t(primary)];
    std::vector<size_t> targets;
    for (const auto& id : selected) {
        if (!context.getBool("all", true) && id != selected.back()) continue;
        const int index = studioMapEntityIndex(id, ws_.map);
        if (index < 0 || entities[size_t(index)].type != entity.type) continue;
        if (write && (lockedIds().contains(id) || hiddenIds().contains(id)))
            throw std::runtime_error("Inspector selection is locked or hidden");
        targets.push_back(size_t(index));
    }
    const auto path = StudioLuaInspector::relativePath(entity.type);
    std::string source;
    const bool exists = StudioLuaInspector::read(inspectorProject_, entity.type, source);
    if (!write) {
        out.set("exists", Json::fromBool(exists));
        out.set("path", str(path));
        out.set("source", str(source));
        if (!exists) out.set("example", str(StudioLuaInspector::example()));
        else try {
            inspector.start(inspectorProject_, entity.type, source);
            out.set("controls", inspector.call(StudioLuaInspector::Call::Inspector, entity, targets.size()));
            out.set("values", entity.extra);
        } catch (const std::runtime_error& failure) {
            // Keep a broken script editable. No UI actions survive a failed load.
            out.set("error", str(failure.what()));
        }
    } else if (context.getStr("op") == "save") {
        if (context["exists"].type() != Json::Type::Bool || !context["expected"].isString() ||
            !context["source"].isString() || context.getBool("exists") != exists || context.getStr("expected") != source)
            throw std::runtime_error("Inspector file changed. Reload before saving.");
        const auto next = context.getStr("source");
        inspector.start(inspectorProject_, entity.type, next);
        inspector.call(StudioLuaInspector::Call::Inspector, entity, targets.size());
        if (!exists || source != next) {
            editor::ProjectAssetWriteLock lease(inspectorProject_);
            std::string actual;
            if (StudioLuaInspector::read(inspectorProject_, entity.type, actual) != exists || actual != source)
                throw std::runtime_error("Inspector file changed. Reload before saving.");
            if (!exists) {
                for (auto directory : {inspectorProject_ / "editor", inspectorProject_ / "editor" / "inspectors"}) {
                    std::error_code ec;
                    fs::create_directory(directory, ec);
                    if (ec || !fs::is_directory(fs::symlink_status(directory)) || fs::canonical(directory) != directory)
                        throw std::runtime_error("Invalid inspector directory");
                }
            }
            editor::ProjectFileEdit edit{inspectorProject_ / path, source, next};
            edit.createOnly = !exists;
            try { editor::applyProjectFileEdits(inspectorProject_, {edit}); }
            catch (const std::exception&) { throw std::runtime_error("Cannot save inspector. Check for external changes."); }
            out.set("changed", Json::fromBool(true));
        }
    } else {
        if (!exists || (context.has("expected") && context.getStr("expected") != source))
            throw std::runtime_error("Inspector file changed. Reload before editing.");
        inspector.start(inspectorProject_, entity.type, source);
        const auto controls = inspector.call(StudioLuaInspector::Call::Inspector, entity, targets.size());
        const auto key = params.getStr("id");
        if (key.empty() || key.size() > 192) throw std::runtime_error("Invalid inspector action");
        const auto edits = inspector.request(controls, entity, targets.size(), key, context);
        std::vector<std::pair<size_t, Json>> pending;
        if (!edits.empty()) for (auto index : targets) {
            auto next = inspector.edited(entities[index], edits);
            if (next != entities[index].extra) pending.emplace_back(index, std::move(next));
        }
        if (!pending.empty()) {
            ws_.map.beginEdit();
            for (auto& [index, extra] : pending) ws_.map.data.entities[index].extra = std::move(extra);
            ws_.map.touched();
            out.set("changed", Json::fromBool(true));
        }
    }
} else if (write) throw std::runtime_error("Inspector no longer available");
reply.set("result", std::move(out));
