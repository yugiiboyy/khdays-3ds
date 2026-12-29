// Ersatz fuer die Bildformate des PC-Ports, die KH2-Modelle von der PS2 nicht brauchen.
#include <stdexcept>
#include "khdays/assets/fbx.h"
#include "khdays/assets/gltf.h"
#include "khdays/assets/image.h"

namespace khdays::assets {
ImportedModel import_fbx(const std::filesystem::path &) { throw std::runtime_error("FBX gibt es auf dem 3DS nicht"); }
ImportedModel import_gltf(const std::filesystem::path &) { throw std::runtime_error("glTF gibt es auf dem 3DS nicht"); }
DecodedTexture read_image(const std::filesystem::path &) { throw std::runtime_error("PNG gibt es auf dem 3DS nicht"); }
} // namespace khdays::assets
