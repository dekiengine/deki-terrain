#pragma once

#include <deki/Object.h>
#include <deki/Scene.h>

namespace DekiTerrain
{

/// The first component of type T in `owner`'s scene, looked for from each
/// root down; null without one. How the Water and the Rocks find the Terrain
/// they lie on.
template <typename T>
T* FirstInScene(const Deki::Object* owner)
{
    const Deki::Scene* scene = owner ? owner->GetOwnerScene() : nullptr;
    if (!scene)
    {
        return nullptr;
    }
    const auto find = [](const auto& self, Deki::Object* object) -> T*
    {
        if (T* found = object->GetComponent<T>())
        {
            return found;
        }
        for (Deki::Object* child : object->GetChildren())
        {
            if (T* found = self(self, child))
            {
                return found;
            }
        }
        return nullptr;
    };
    for (Deki::Object* root : scene->GetObjects())
    {
        if (T* found = find(find, root))
        {
            return found;
        }
    }
    return nullptr;
}

}  // namespace DekiTerrain
