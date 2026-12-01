#pragma once

#include "../primitives/iprimitive.hpp"
#include "../lights/ILight.hpp"
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace RayTracer {
    // Factory pattern: maps a scene-file keyword (e.g. "sphere") to a function that
    // builds the corresponding object from its numeric parameters.
    // Adding a new primitive or light = registering one creator, the parser is untouched.
    template <typename Product>
    class Factory {
        public:
            struct Creation {
                std::shared_ptr<Product> object;
                Math::Point3D pivot; // reference point used for rotation / scale
            };
            // Returns a null object if the values are invalid (e.g. negative radius).
            using Creator = std::function<Creation(const std::vector<double> &)>;

            struct Entry {
                std::size_t minArgs;
                std::size_t maxArgs;
                std::string usage;
                Creator create;
            };

            void registerCreator(const std::string &name, std::size_t minArgs,
                std::size_t maxArgs, const std::string &usage, Creator creator)
            {
                entries[name] = Entry{minArgs, maxArgs, usage, std::move(creator)};
            }

            const Entry *find(const std::string &name) const
            {
                auto it = entries.find(name);
                return it == entries.end() ? nullptr : &it->second;
            }

            // Every registered keyword (used by the editor's "add" menu).
            std::vector<std::string> names() const
            {
                std::vector<std::string> result;
                for (const auto &e : entries)
                    result.push_back(e.first);
                return result;
            }

        private:
            std::map<std::string, Entry> entries;
    };

    using PrimitiveFactory = Factory<IPrimitive>;
    using LightFactory = Factory<ILight>;

    // Factories pre-filled with every built-in primitive / light.
    const PrimitiveFactory &defaultPrimitiveFactory();
    const LightFactory &defaultLightFactory();
}
