#include <Z/Mana/Types/Substitution.hpp>
#include <algorithm>
#include <cassert>
#include <type_traits>
#include <utility>

namespace Z::Mana::Types {
    TypeId substitute(TypeTable& types, TypeId id, std::span<const TypeId> from,
                      std::span<const TypeId> to) {
        assert(from.size() == to.size());
        if (from.empty()) return id;
        const auto part = [&](TypeId inner) {
            return substitute(types, inner, from, to);
        };
        return std::visit(
            [&]<typename T>(const T& type) -> TypeId {
                if constexpr (std::is_same_v<T, PointerType>) {
                    return types.intern(
                        PointerType{part(type.pointee), type.mutability});
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    return types.intern(
                        ArrayType{part(type.element), type.size});
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    const auto parameter = part(type.parameter);
                    return types.intern(
                        FunctionType{parameter, part(type.result)});
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    if (type.arguments.empty()) return id;
                    auto named = type;
                    for (auto& argument: named.arguments) {
                        argument = part(argument);
                    }
                    return types.intern(std::move(named));
                } else {
                    const auto found = std::ranges::find(from, id);
                    return found != from.end() ? to[static_cast<std::size_t>(
                                                     found - from.begin())]
                                               : id;
                }
            },
            types.get(id));
    }

    void collect_leaves(const TypeTable& types, TypeId id,
                        std::vector<TypeId>& out) {
        std::visit(
            [&]<typename T>(const T& type) {
                if constexpr (std::is_same_v<T, PointerType>) {
                    collect_leaves(types, type.pointee, out);
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    collect_leaves(types, type.element, out);
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    collect_leaves(types, type.parameter, out);
                    collect_leaves(types, type.result, out);
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    for (const auto argument: type.arguments) {
                        collect_leaves(types, argument, out);
                    }
                } else if (std::ranges::find(out, id) == out.end()) {
                    out.push_back(id);
                }
            },
            types.get(id));
    }
}  // namespace Z::Mana::Types
