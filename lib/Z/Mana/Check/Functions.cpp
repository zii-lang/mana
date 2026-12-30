#include <algorithm>
#include <cassert>
#include <ranges>
#include <utility>

#include "BodyChecker.hpp"

namespace Z::Mana::Check {
    BodyChecker::Signature BodyChecker::signature(
        const Function& node, std::optional<TypeId> expected) {
        // What is not written can come from the outside: from
        // `let f : A -> B = func(a) { … };` or a parameter of a function type.
        const auto next = [&]() -> std::optional<TypeId> {
            if (!expected) return std::nullopt;
            const auto* function =
                std::get_if<FunctionType>(&this->get(*expected));
            expected = function != nullptr ? std::optional(function->result)
                                           : std::nullopt;
            if (function == nullptr) return std::nullopt;
            return function->parameter;
        };

        Signature  out{};
        const auto parameters = std::span(node.arg_begin(), node.arg_end());
        for (const auto& parameter: parameters) {
            const auto from_outside = next();
            if (parameter->is_vararg()) {
                m_module.unsupported(*parameter, "a variadic parameter");
                out.parameters.push_back(m_module.error());
            } else if (parameter->get_annotation()) {
                out.parameters.push_back(
                    m_module.type_of(parameter->get_annotation(), *this));
            } else if (from_outside) {
                out.parameters.push_back(*from_outside);
            } else {
                out.parameters.push_back(
                    m_inference.fresh(VariableKind::Any, "T-Func",
                                      m_module.span(*parameter->get_name())));
            }
        }
        // `func() : B` has the type `unit -> B`.
        if (parameters.empty()) next();

        if (node.get_return_type()) {
            out.result = m_module.type_of(node.get_return_type(), *this);
        } else if (expected) {
            out.result = *expected;
        } else {
            out.result = m_inference.fresh(VariableKind::Any, "T-Func",
                                           m_module.span(node));
        }

        out.type = out.result;
        for (const auto parameter: out.parameters | std::views::reverse) {
            out.type = this->intern(FunctionType{parameter, out.type});
        }
        if (parameters.empty()) {
            out.type = this->intern(
                FunctionType{this->intern(UnitType{}), out.result});
        }
        return out;
    }

    ExpressionId BodyChecker::function(const Function&  node,
                                       const Signature& signature) {
        const auto span            = m_module.span(node);
        const auto type_parameters = m_module.type_parameters(node);
        m_module.check_default_arguments(type_parameters, *this);
        std::vector<LocalId> parameters;
        for (std::size_t i = 0; i < node.get_argc(); ++i) {
            const auto local = std::get<LocalId>(
                m_module.entity(node.get_arg_at(i)->get_name()));
            m_body.locals.emplace(local,
                                  TypedLocal{signature.parameters[i], false});
            m_new_locals.push_back(local);
            parameters.push_back(local);
        }

        // Loops and labels outside a function are not visible in it (T-Func).
        auto outer         = std::exchange(m_enclosing, {});
        m_enclosing.result = signature.result;
        // The value of the body is the result (K2).
        const auto body = this->statement(node.get_body(),
                                          Expected{signature.result, "T-Func"});
        if (this->is_never(m_body[*body].type) &&
            !m_enclosing.returns_a_value) {
            m_diverging.push_back(signature.result);
        }
        m_enclosing = std::move(outer);

        return this->add(
            FunctionExpression{{type_parameters.begin(), type_parameters.end()},
                               std::move(parameters),
                               signature.result,
                               *body},
            signature.type, span);
    }

    TypeId BodyChecker::begin_function(const Let& node) {
        std::optional<TypeId> expected;
        const auto&           function = *as<Function>(node.get_initializer());
        // The annotation of a generic one was reported.
        if (node.get_annotation() &&
            m_module.type_parameters(function).empty()) {
            expected = m_module.type_of(node.get_annotation(), *this);
        }
        m_signature = this->signature(function, expected);
        if (expected && !m_inference.unify(m_signature->type, *expected)) {
            this->report_mismatch(m_signature->type, *expected, "T-Let",
                                  m_module.span(*node.get_initializer()));
        }
        return m_signature->type;
    }

    ExpressionId BodyChecker::finish_function(const Let& node) {
        assert(m_signature);
        return this->function(*as<Function>(node.get_initializer()),
                              *m_signature);
    }

    ExpressionId BodyChecker::call(ExpressionId                 function,
                                   std::span<const ZExpression> values,
                                   Span                         span,
                                   std::optional<Expected>      expected) {
        auto type = m_body[function].type;

        std::vector<ExpressionId> arguments;
        const auto                rest = [&] {
            // Finds the mistakes in arguments that belong to no parameter.
            for (auto i = arguments.size(); i < values.size(); ++i) {
                arguments.push_back(this->infer(values[i]));
            }
        };

        if (expected) {
            auto        result = type;
            std::size_t count  = 0;
            while (count < std::max<std::size_t>(values.size(), 1)) {
                const auto* callee =
                    std::get_if<FunctionType>(&this->get(result));
                if (callee == nullptr) break;
                result = callee->result;
                ++count;
            }
            if (count > 0 && count >= values.size() &&
                !this->expect(result, *expected, span)) {
                m_inference.give_up(type);
                rest();
                return this->add_error(span);
            }
        }

        if (values.size() == 0) {
            const auto unit = this->intern(UnitType{});
            if (m_inference.kind_of(type) == VariableKind::Any) {
                const auto result =
                    m_inference.fresh(VariableKind::Any, "T-App0", span);
                m_inference.unify(type,
                                  this->intern(FunctionType{unit, result}));
            }
            const auto* callee = std::get_if<FunctionType>(&this->get(type));
            if (callee != nullptr) {
                if (!m_inference.unify(callee->parameter, unit)) {
                    m_context.report(
                        DiagnosticCode::WrongArguments, "T-App0", span,
                        "this function needs an argument of type " +
                            this->describe(callee->parameter));
                    m_inference.give_up(type);
                    return this->add_error(span);
                }
                return this->add(CallExpression{function, {}}, callee->result,
                                 span);
            }
        }

        while (arguments.size() < values.size()) {
            const auto& argument = values[arguments.size()];
            const auto* callee   = std::get_if<FunctionType>(&this->get(type));
            if (callee != nullptr) {
                arguments.push_back(
                    this->check(argument, callee->parameter, "T-App"));
                type = callee->result;
            } else if (m_inference.kind_of(type) == VariableKind::Any) {
                // The use decides that this is a function.
                const auto id = this->infer(argument);
                const auto result =
                    m_inference.fresh(VariableKind::Any, "T-App", span);
                if (!m_inference.unify(type, this->intern(FunctionType{
                                                 m_body[id].type, result}))) {
                    m_context.report(DiagnosticCode::TypeMismatch, "T-App",
                                     span,
                                     "a function cannot take itself as an "
                                     "argument");
                    m_inference.give_up(type);
                    m_inference.give_up(result);
                }
                arguments.push_back(id);
                type = result;
            } else {
                break;
            }
        }
        if (values.size() > 0 && arguments.size() == values.size()) {
            return this->add(CallExpression{function, std::move(arguments)},
                             type, span);
        }

        // The callee is not a function, or not of so many parameters.
        if (!std::holds_alternative<ErrorType>(this->get(type)) &&
            !this->is_never(type)) {
            if (arguments.empty()) {
                m_context.report(DiagnosticCode::InvalidOperand, "T-App",
                                 m_body[function].span,
                                 this->describe(type) +
                                     " cannot be called: it is not a function");
            } else {
                m_context.report(DiagnosticCode::WrongArguments, "T-App",
                                 m_module.span(*values[arguments.size()]),
                                 "too many arguments: the call already gives " +
                                     this->describe(type));
            }
        }
        m_inference.give_up(m_body[function].type);
        rest();
        return this->is_never(type) ? function : this->add_error(span);
    }
}  // namespace Z::Mana::Check
