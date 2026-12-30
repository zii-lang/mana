#include <Z/Mana/Types/TypeTable.hpp>
#include <cassert>
#include <functional>
#include <type_traits>
#include <utility>

namespace Z::Mana::Types {
    namespace {
        void combine(std::size_t& seed, std::uint64_t value) {
            seed ^= std::hash<std::uint64_t>{}(value) + 0x9e3779b9 +
                    (seed << 6) + (seed >> 2);
        }
    }  // namespace

    std::size_t TypeTable::Hash::operator()(const Type& type) const noexcept {
        std::size_t seed = type.index();
        std::visit(
            [&seed]<typename T>(const T& value) {
                if constexpr (std::is_same_v<T, IntType> ||
                              std::is_same_v<T, FloatType>) {
                    combine(seed, std::to_underlying(value.kind));
                } else if constexpr (std::is_same_v<T, PointerType>) {
                    combine(seed, value.pointee.value);
                    combine(seed, std::to_underlying(value.mutability));
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    combine(seed, value.element.value);
                    combine(seed, value.size);
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    combine(seed, value.parameter.value);
                    combine(seed, value.result.value);
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    combine(seed, value.declaration.value);
                    for (const auto argument: value.arguments) {
                        combine(seed, argument.value);
                    }
                } else if constexpr (std::is_same_v<T, ParameterType>) {
                    combine(seed, value.parameter);
                } else if constexpr (std::is_same_v<T, InferenceType>) {
                    combine(seed, value.variable);
                } else {
                    // A new kind with fields needs a branch above.
                    static_assert(std::is_empty_v<T>);
                }
            },
            type);
        return seed;
    }

    TypeId TypeTable::intern(Type type) {
        const auto next = TypeId{static_cast<std::uint32_t>(m_types.size())};

        const auto [entry, inserted] = m_ids.try_emplace(std::move(type), next);
        if (inserted) {
            m_types.push_back(&entry->first);
        }
        return entry->second;
    }

    const Type& TypeTable::get(TypeId id) const {
        assert(id.value < m_types.size());
        return *m_types[id.value];
    }
}  // namespace Z::Mana::Types
