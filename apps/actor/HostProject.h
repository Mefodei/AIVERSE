// Moving between the projects of one package in a running actor client: a game's lobby and its levels, or a
// hub and its dungeons. The host closes the current project between frames (GPU idle, App::shutdown) and opens
// the next one in the same window, with the same platform, device and audio output; nothing restarts.
//   client::requestProject(client::siblingProject("dungeon"));
// A packaged client that ships several projects names the one it starts with in the content root's
// game.json: {"module": "actor", "project": "packs/lobby"}.
#pragma once
#include <cstddef>
#include <string>

namespace aiverse::client {

// Opens `project` (a content path, as --project takes it) at the start of the next frame. The last call wins.
// Only a local game switches (not --connect / --listen): the request is refused with a message otherwise.
void requestProject(const std::string& project, size_t mapIndex = 0);
// The open project's folder as the host reads it ("" for the content root).
const std::string& currentProject();
// A project next to the open one: "<parent of currentProject()>/<name>".
std::string siblingProject(const std::string& name);

}  // namespace aiverse::client
