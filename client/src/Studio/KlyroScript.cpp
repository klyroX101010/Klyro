#include "KlyroScript.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace {

enum class TokenType
{
    Identifier,
    String,
    Number,
    LeftParen,
    RightParen,
    Comma,
    Separator,
    End,
};

struct Token
{
    TokenType type = TokenType::End;
    std::string text;
    float number = 0.0f;
    size_t line = 1;
};

struct Statement
{
    std::string name;
    std::vector<Token> arguments;
    size_t line = 1;
};

bool IsIdentifierStart(char value)
{
    return (value >= 'a' && value <= 'z') ||
           (value >= 'A' && value <= 'Z') || value == '_';
}

bool IsIdentifierPart(char value)
{
    return IsIdentifierStart(value) || (value >= '0' && value <= '9');
}

bool Tokenize(const std::string& source, std::vector<Token>& tokens,
              std::string& error)
{
    if (source.size() > 16384)
    {
        error = "Script exceeds the 16 KB limit";
        return false;
    }

    size_t line = 1;
    for (size_t index = 0; index < source.size();)
    {
        const char current = source[index];
        if (current == ' ' || current == '\t')
        {
            ++index;
            continue;
        }
        if (current == '\r')
        {
            ++index;
            continue;
        }
        if (current == '\n' || current == ';')
        {
            tokens.push_back({TokenType::Separator, {}, 0.0f, line});
            if (current == '\n')
                ++line;
            ++index;
            continue;
        }
        if (current == '-' && index + 1 < source.size() &&
            source[index + 1] == '-')
        {
            while (index < source.size() && source[index] != '\n')
                ++index;
            continue;
        }
        if (current == '(' || current == ')' || current == ',')
        {
            const TokenType type = current == '(' ? TokenType::LeftParen :
                                   current == ')' ? TokenType::RightParen :
                                                    TokenType::Comma;
            tokens.push_back({type, std::string(1, current), 0.0f, line});
            ++index;
            continue;
        }
        if (current == '"')
        {
            const size_t tokenLine = line;
            ++index;
            std::string value;
            bool closed = false;
            while (index < source.size())
            {
                const char character = source[index++];
                if (character == '"')
                {
                    closed = true;
                    break;
                }
                if (character == '\n')
                {
                    ++line;
                    error = "Line " + std::to_string(tokenLine) +
                        ": string literals cannot span lines";
                    return false;
                }
                if (character == '\\')
                {
                    if (index >= source.size())
                        break;
                    const char escaped = source[index++];
                    if (escaped == 'n')
                        value.push_back('\n');
                    else if (escaped == 't')
                        value.push_back('\t');
                    else if (escaped == '"' || escaped == '\\')
                        value.push_back(escaped);
                    else
                    {
                        error = "Line " + std::to_string(tokenLine) +
                            ": unsupported string escape";
                        return false;
                    }
                }
                else
                {
                    value.push_back(character);
                }
            }
            if (!closed)
            {
                error = "Line " + std::to_string(tokenLine) +
                    ": unterminated string";
                return false;
            }
            tokens.push_back({TokenType::String, std::move(value), 0.0f, tokenLine});
            continue;
        }
        if (IsIdentifierStart(current))
        {
            const size_t start = index++;
            while (index < source.size() && IsIdentifierPart(source[index]))
                ++index;
            tokens.push_back({
                TokenType::Identifier, source.substr(start, index - start),
                0.0f, line,
            });
            continue;
        }
        if ((current >= '0' && current <= '9') ||
            ((current == '-' || current == '+') && index + 1 < source.size() &&
             ((source[index + 1] >= '0' && source[index + 1] <= '9') ||
              source[index + 1] == '.')) ||
            (current == '.' && index + 1 < source.size() &&
             source[index + 1] >= '0' && source[index + 1] <= '9'))
        {
            const size_t start = index;
            char* end = nullptr;
            const float value = std::strtof(source.c_str() + index, &end);
            if (end == source.c_str() + index || !std::isfinite(value))
            {
                error = "Line " + std::to_string(line) +
                    ": invalid numeric literal";
                return false;
            }
            index = static_cast<size_t>(end - source.c_str());
            tokens.push_back({
                TokenType::Number, source.substr(start, index - start), value, line,
            });
            continue;
        }

        error = "Line " + std::to_string(line) + ": unexpected character";
        return false;
    }

    tokens.push_back({TokenType::End, {}, 0.0f, line});
    return true;
}

bool ParseStatements(const std::vector<Token>& tokens,
                     std::vector<Statement>& statements, std::string& error)
{
    size_t index = 0;
    auto fail = [&](size_t line, const std::string& message)
    {
        error = "Line " + std::to_string(line) + ": " + message;
        return false;
    };

    while (tokens[index].type != TokenType::End)
    {
        if (tokens[index].type == TokenType::Separator)
        {
            ++index;
            continue;
        }
        if (tokens[index].type != TokenType::Identifier)
            return fail(tokens[index].line, "expected a function name");

        Statement statement;
        statement.name = tokens[index].text;
        statement.line = tokens[index].line;
        ++index;
        if (tokens[index].type != TokenType::LeftParen)
            return fail(statement.line, "expected '(' after function name");
        ++index;

        if (tokens[index].type != TokenType::RightParen)
        {
            while (true)
            {
                if (tokens[index].type != TokenType::String &&
                    tokens[index].type != TokenType::Number &&
                    tokens[index].type != TokenType::Identifier)
                    return fail(tokens[index].line,
                                "expected a string, number, or variable argument");
                statement.arguments.push_back(tokens[index++]);
                if (tokens[index].type == TokenType::RightParen)
                    break;
                if (tokens[index].type != TokenType::Comma)
                    return fail(tokens[index].line, "expected ',' between arguments");
                ++index;
            }
        }
        ++index;
        if (tokens[index].type != TokenType::Separator &&
            tokens[index].type != TokenType::End)
            return fail(tokens[index].line, "expected a new line after the statement");
        if (statement.arguments.size() > 8)
            return fail(statement.line, "too many function arguments");
        statements.push_back(std::move(statement));
        if (statements.size() > 256)
            return fail(tokens[index].line, "script exceeds 256 statements");
    }
    return true;
}

StudioPart* FindPart(StudioProject& project, const std::string& name)
{
    for (StudioPart& part : project.parts)
    {
        if (part.name == name)
            return &part;
    }
    return nullptr;
}

bool HasArguments(const Statement& statement, size_t count,
                  std::string& error)
{
    if (statement.arguments.size() == count)
        return true;
    error = "Line " + std::to_string(statement.line) +
        ": " + statement.name + " expects " + std::to_string(count) +
        " arguments";
    return false;
}

bool ReadName(const Statement& statement, const std::vector<Token>& arguments,
              std::string& name, std::string& error)
{
    if (arguments.empty() || arguments[0].type != TokenType::String ||
        arguments[0].text.empty() || arguments[0].text.size() > 48)
    {
        error = "Line " + std::to_string(statement.line) +
            ": the first argument must be a non-empty part name";
        return false;
    }
    for (unsigned char character : arguments[0].text)
    {
        if (character < 0x20 || character == 0x7f)
        {
            error = "Line " + std::to_string(statement.line) +
                ": part names cannot contain control characters";
            return false;
        }
    }
    name = arguments[0].text;
    return true;
}

bool ReadNumber(const Statement& statement, const Token& token,
                const std::unordered_map<std::string, float>& variables,
                float& result, std::string& error)
{
    if (token.type == TokenType::Number)
    {
        result = token.number;
        return true;
    }
    if (token.type == TokenType::Identifier)
    {
        const auto found = variables.find(token.text);
        if (found != variables.end())
        {
            result = found->second;
            return true;
        }
        error = "Line " + std::to_string(statement.line) +
            ": no variable named '" + token.text + "'";
        return false;
    }
    error = "Line " + std::to_string(statement.line) +
        ": expected a number or numeric variable";
    return false;
}

bool ReadNumbers(const Statement& statement, size_t first, glm::vec3& result,
                 const std::unordered_map<std::string, float>& variables,
                 std::string& error)
{
    for (size_t i = 0; i < 3; ++i)
    {
        const Token& token = statement.arguments[first + i];
        float value = 0.0f;
        if (!ReadNumber(statement, token, variables, value, error))
            return false;
        result[static_cast<glm::length_t>(i)] = value;
    }
    return true;
}

bool ExpandFunctions(const std::vector<Statement>& statements,
                     std::vector<Statement>& executable, std::string& error,
                     KlyroScriptRuntime& runtime,
                     const std::string& functionToExecute)
{
    std::unordered_map<std::string, std::vector<Statement>> functions;
    std::vector<Statement> topLevel;
    std::string currentFunction;
    for (const Statement& statement : statements)
    {
        if (statement.name == "function")
        {
            if (!currentFunction.empty())
            {
                error = "Line " + std::to_string(statement.line) +
                    ": functions cannot be nested";
                return false;
            }
            if (!HasArguments(statement, 1, error))
                return false;
            std::string name;
            if (!ReadName(statement, statement.arguments, name, error))
                return false;
            if (functions.count(name))
            {
                error = "Line " + std::to_string(statement.line) +
                    ": function '" + name + "' is already defined";
                return false;
            }
            functions.emplace(name, std::vector<Statement>{});
            currentFunction = std::move(name);
            continue;
        }
        if (statement.name == "end")
        {
            if (!HasArguments(statement, 0, error))
                return false;
            if (currentFunction.empty())
            {
                error = "Line " + std::to_string(statement.line) +
                    ": end() has no matching function";
                return false;
            }
            currentFunction.clear();
            continue;
        }
        if (currentFunction.empty())
            topLevel.push_back(statement);
        else
            functions[currentFunction].push_back(statement);
    }
    if (!currentFunction.empty())
    {
        error = "Function '" + currentFunction + "' is missing end()";
        return false;
    }
    if (!functionToExecute.empty())
    {
        const auto function = functions.find(functionToExecute);
        if (function == functions.end())
        {
            error = "No function named '" + functionToExecute + "'";
            return false;
        }
        topLevel = function->second;
    }

    std::function<bool(const std::vector<Statement>&, int)> expand;
    expand = [&](const std::vector<Statement>& source, int depth)
    {
        for (const Statement& statement : source)
        {
            if (statement.name == "after" || statement.name == "every" ||
                statement.name == "onTouch" || statement.name == "onJoin" ||
                statement.name == "onLeave" || statement.name == "onUse" ||
                statement.name == "onClick")
            {
                const bool useEvent = statement.name == "onUse" ||
                                      statement.name == "onClick";
                if (!functionToExecute.empty() || depth > 0)
                {
                    error = "Line " + std::to_string(statement.line) +
                        ": events must be declared at top level";
                    return false;
                }
                if (statement.name == "onJoin" || statement.name == "onLeave")
                {
                    if (!HasArguments(statement, 1, error))
                        return false;
                    std::string functionName;
                    if (statement.arguments[0].type != TokenType::String ||
                        !ReadName(statement, statement.arguments, functionName, error))
                    {
                        if (error.empty())
                            error = "Line " + std::to_string(statement.line) +
                                ": " + statement.name + " expects a function name";
                        return false;
                    }
                    if (!functions.count(functionName))
                    {
                        error = "Line " + std::to_string(statement.line) +
                            ": no function named '" + functionName + "'";
                        return false;
                    }
                    auto& list = statement.name == "onJoin" ? runtime.joinFunctions
                                                             : runtime.leaveFunctions;
                    if (list.size() >= 16)
                    {
                        error = "Line " + std::to_string(statement.line) +
                            ": script exceeds the 16-player-event limit";
                        return false;
                    }
                    list.push_back(std::move(functionName));
                    continue;
                }
                if (statement.name == "after" || statement.name == "every")
                {
                    if (!HasArguments(statement, 2, error))
                        return false;
                    const float minimum = statement.name == "every" ? 0.1f : 0.0f;
                    if (statement.arguments[0].type != TokenType::Number ||
                        statement.arguments[0].number < minimum ||
                        statement.arguments[0].number > 3600.0f)
                    {
                        error = "Line " + std::to_string(statement.line) +
                            ": " + statement.name + " delay must be between " +
                            (statement.name == "every" ? "0.1" : "0") +
                            " and 3600 seconds";
                        return false;
                    }
                    std::string functionName;
                    if (statement.arguments[1].type != TokenType::String ||
                        !ReadName(statement, {statement.arguments[1]},
                                  functionName, error))
                    {
                        if (error.empty())
                            error = "Line " + std::to_string(statement.line) +
                                ": " + statement.name + " expects a function name";
                        return false;
                    }
                    if (!functions.count(functionName))
                    {
                        error = "Line " + std::to_string(statement.line) +
                            ": no function named '" + functionName + "'";
                        return false;
                    }
                    if (statement.name == "after")
                    {
                        if (runtime.timers.size() >= 64)
                        {
                            error = "Script exceeds the 64-timer limit";
                            return false;
                        }
                        runtime.timers.push_back({
                            statement.arguments[0].number, std::move(functionName),
                        });
                    }
                    else
                    {
                        if (runtime.loops.size() >= 32)
                        {
                            error = "Script exceeds the 32-loop limit";
                            return false;
                        }
                        const float interval = statement.arguments[0].number;
                        runtime.loops.push_back({
                            interval, interval, std::move(functionName),
                        });
                    }
                    continue;
                }
                {
                    if (!HasArguments(statement, 2, error))
                        return false;
                    std::string partName;
                    std::string functionName;
                    if (!ReadName(statement, statement.arguments, partName, error) ||
                        statement.arguments[1].type != TokenType::String ||
                        !ReadName(statement, {statement.arguments[1]},
                                  functionName, error))
                    {
                        if (error.empty())
                            error = "Line " + std::to_string(statement.line) +
                                ": " + statement.name +
                                " expects an object and function name";
                        return false;
                    }
                    if (!functions.count(functionName))
                    {
                        error = "Line " + std::to_string(statement.line) +
                            ": no function named '" + functionName + "'";
                        return false;
                    }
                    if (useEvent)
                    {
                        if (runtime.useEvents.size() >= 64)
                        {
                            error = "Script exceeds the 64-use-event limit";
                            return false;
                        }
                        runtime.useEvents.push_back({
                            std::move(partName), std::move(functionName),
                        });
                    }
                    else
                    {
                        if (runtime.touchEvents.size() >= 64)
                        {
                            error = "Script exceeds the 64-touch-event limit";
                            return false;
                        }
                        runtime.touchEvents.push_back({
                            std::move(partName), std::move(functionName), false,
                        });
                    }
                }
                continue;
            }
            if (statement.name != "call")
            {
                executable.push_back(statement);
                if (executable.size() > 256)
                {
                    error = "Script expands beyond 256 statements";
                    return false;
                }
                continue;
            }
            if (!HasArguments(statement, 1, error))
                return false;
            std::string name;
            if (!ReadName(statement, statement.arguments, name, error))
                return false;
            const auto function = functions.find(name);
            if (function == functions.end())
            {
                error = "Line " + std::to_string(statement.line) +
                    ": no function named '" + name + "'";
                return false;
            }
            if (depth >= 8)
            {
                error = "Line " + std::to_string(statement.line) +
                    ": function call depth exceeds the 8-level limit";
                return false;
            }
            if (!expand(function->second, depth + 1))
                return false;
        }
        return true;
    };
    return expand(topLevel, 0);
}

}

namespace {

KlyroScriptResult RunKlyroScriptInternal(StudioProject& targetProject,
                                         KlyroScriptRuntime& targetRuntime,
                                         const std::string& functionToExecute)
{
    StudioProject project = targetProject;
    KlyroScriptRuntime runtime = targetRuntime;
    if (functionToExecute.empty())
        runtime = KlyroScriptRuntime{};
    KlyroScriptResult result;
    std::vector<Token> tokens;
    if (!Tokenize(project.script, tokens, result.error))
        return result;

    std::vector<Statement> statements;
    if (!ParseStatements(tokens, statements, result.error))
        return result;

    std::vector<Statement> executable;
    if (!ExpandFunctions(statements, executable, result.error, runtime,
                         functionToExecute))
        return result;
    std::unordered_map<std::string, float> variables = runtime.variables;

    for (const Statement& statement : executable)
    {
        const auto& arguments = statement.arguments;
        if (statement.name == "print")
        {
            if (!HasArguments(statement, 1, result.error))
                return result;
            if (arguments[0].type != TokenType::String)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": print expects a string";
                return result;
            }
            if (!result.output.empty())
                result.output.push_back('\n');
            result.output += arguments[0].text;
            if (result.output.size() > 4096)
            {
                result.error = "Script output exceeds the 4 KB limit";
                return result;
            }
            continue;
        }

        if (statement.name == "set" || statement.name == "add")
        {
            if (!HasArguments(statement, 2, result.error))
                return result;
            std::string name;
            if (!ReadName(statement, arguments, name, result.error))
                return result;
            float value = 0.0f;
            if (!ReadNumber(statement, arguments[1], variables, value, result.error))
                return result;
            if (!std::isfinite(value) || std::abs(value) > 1000000.0f)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": variable values must be between -1000000 and 1000000";
                return result;
            }
            auto variable = variables.find(name);
            if (statement.name == "add")
            {
                if (variable == variables.end())
                {
                    result.error = "Line " + std::to_string(statement.line) +
                        ": no variable named '" + name + "'";
                    return result;
                }
                value += variable->second;
                if (!std::isfinite(value) || std::abs(value) > 1000000.0f)
                {
                    result.error = "Line " + std::to_string(statement.line) +
                        ": variable value is out of range";
                    return result;
                }
            }
            else if (variable == variables.end() && variables.size() >= 64)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": script exceeds the 64-variable limit";
                return result;
            }
            variables[name] = value;
            continue;
        }

        if (statement.name == "printVar")
        {
            if (!HasArguments(statement, 1, result.error))
                return result;
            std::string name;
            if (!ReadName(statement, arguments, name, result.error))
                return result;
            const auto variable = variables.find(name);
            if (variable == variables.end())
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": no variable named '" + name + "'";
                return result;
            }
            if (!result.output.empty())
                result.output.push_back('\n');
            std::ostringstream value;
            value << variable->second;
            result.output += value.str();
            if (result.output.size() > 4096)
            {
                result.error = "Script output exceeds the 4 KB limit";
                return result;
            }
            continue;
        }

        if (statement.name == "giveCoins" || statement.name == "setHealth")
        {
            if (!HasArguments(statement, 1, result.error))
                return result;
            float value = 0.0f;
            if (!ReadNumber(statement, arguments[0], variables, value, result.error))
                return result;
            if (std::floor(value) != value)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": " + statement.name + " expects a whole number";
                return result;
            }
            if (statement.name == "giveCoins")
            {
                if (value < -10000.0f || value > 10000.0f)
                {
                    result.error = "Line " + std::to_string(statement.line) +
                        ": coin change must be between -10000 and 10000";
                    return result;
                }
                result.coinsDelta = std::clamp(
                    result.coinsDelta + static_cast<int>(value), -100000, 100000);
            }
            else
            {
                if (value < 0.0f || value > 100.0f)
                {
                    result.error = "Line " + std::to_string(statement.line) +
                        ": health must be between 0 and 100";
                    return result;
                }
                result.hasHealth = true;
                result.health = static_cast<int>(value);
            }
            continue;
        }

        if (statement.name == "setTeam")
        {
            if (!HasArguments(statement, 1, result.error))
                return result;
            if (arguments[0].type != TokenType::String ||
                arguments[0].text.empty() || arguments[0].text.size() > 24)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": setTeam expects a team name between 1 and 24 characters";
                return result;
            }
            for (unsigned char character : arguments[0].text)
            {
                if (character < 0x20 || character == 0x7f)
                {
                    result.error = "Line " + std::to_string(statement.line) +
                        ": team names cannot contain control characters";
                    return result;
                }
            }
            result.hasTeam = true;
            result.team = arguments[0].text;
            continue;
        }

        if (statement.name == "teleport")
        {
            if (!HasArguments(statement, 3, result.error))
                return result;
            glm::vec3 position(0.0f);
            if (!ReadNumbers(statement, 0, position, variables, result.error))
                return result;
            if (position.x < -10000.0f || position.x > 10000.0f ||
                position.y < -100.0f || position.y > 1000.0f ||
                position.z < -10000.0f || position.z > 10000.0f)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": teleport position is out of range";
                return result;
            }
            result.hasTeleport = true;
            result.teleport = position;
            continue;
        }

        if (statement.name == "endRound")
        {
            if (!HasArguments(statement, 0, result.error))
                return result;
            result.roundEnded = true;
            continue;
        }

        if (statement.name == "material" || statement.name == "texture")
        {
            if (!HasArguments(statement, 2, result.error))
                return result;
            std::string name;
            if (!ReadName(statement, arguments, name, result.error))
                return result;
            if (arguments[1].type != TokenType::String)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": " + statement.name + " expects a text value";
                return result;
            }
            StudioPart* part = FindPart(project, name);
            if (!part)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": no part named '" + name + "'";
                return result;
            }
            if (statement.name == "material")
            {
                if (!IsStudioMaterial(arguments[1].text))
                {
                    result.error = "Line " + std::to_string(statement.line) +
                        ": unknown material '" + arguments[1].text + "'";
                    return result;
                }
                part->material = arguments[1].text;
            }
            else
            {
                if (!IsStudioTexture(arguments[1].text))
                {
                    result.error = "Line " + std::to_string(statement.line) +
                        ": unknown texture '" + arguments[1].text + "'";
                    return result;
                }
                part->texture = arguments[1].text;
            }
            continue;
        }

        if (statement.name == "remove")
        {
            if (!HasArguments(statement, 1, result.error))
                return result;
            std::string name;
            if (!ReadName(statement, arguments, name, result.error))
                return result;
            bool removed = false;
            for (auto part = project.parts.begin(); part != project.parts.end(); ++part)
            {
                if (part->name == name)
                {
                    project.parts.erase(part);
                    removed = true;
                    break;
                }
            }
            if (removed)
                continue;
            result.error = "Line " + std::to_string(statement.line) +
                ": no part named '" + name + "'";
            return result;
        }

        if (statement.name == "spawn" || statement.name == "hazard")
        {
            const size_t expectedArguments = statement.name == "spawn" ? 1 : 2;
            if (!HasArguments(statement, expectedArguments, result.error))
                return result;
            std::string name;
            if (!ReadName(statement, arguments, name, result.error))
                return result;
            StudioPart* part = FindPart(project, name);
            if (!part)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": no part named '" + name + "'";
                return result;
            }
            if (statement.name == "spawn")
            {
                part->kind = "Spawn";
                part->damage = 0;
                part->color = {0.2f, 0.75f, 0.38f};
                continue;
            }
            float damage = 0.0f;
            if (!ReadNumber(statement, arguments[1], variables, damage, result.error))
                return result;
            if (damage < 1.0f || damage > 100.0f ||
                std::floor(damage) != damage)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": hazard damage must be an integer between 1 and 100";
                return result;
            }
            part->kind = "Hazard";
            part->damage = static_cast<int>(damage);
            part->color = {0.9f, 0.18f, 0.15f};
            continue;
        }

        if (statement.name == "part")
        {
            if (!HasArguments(statement, 7, result.error))
                return result;
            std::string name;
            if (!ReadName(statement, arguments, name, result.error))
                return result;
            if (FindPart(project, name))
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": a part with that name already exists";
                return result;
            }
            if (project.parts.size() >= 256)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": project has reached the 256-part limit";
                return result;
            }
            StudioPart part;
            part.name = std::move(name);
            if (!ReadNumbers(statement, 1, part.position, variables, result.error) ||
                !ReadNumbers(statement, 4, part.size, variables, result.error))
                return result;
            if (part.position.x < -10000.0f || part.position.x > 10000.0f ||
                part.position.y < -10000.0f || part.position.y > 10000.0f ||
                part.position.z < -10000.0f || part.position.z > 10000.0f)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": position values must be between -10000 and 10000";
                return result;
            }
            if (part.size.x <= 0.05f || part.size.y <= 0.05f ||
                part.size.z <= 0.05f || part.size.x > 1000.0f ||
                part.size.y > 1000.0f || part.size.z > 1000.0f)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": part size must be between 0.05 and 1000";
                return result;
            }
            project.parts.push_back(std::move(part));
            continue;
        }

        if (statement.name != "move" && statement.name != "resize" &&
            statement.name != "rotate" && statement.name != "color")
        {
            result.error = "Line " + std::to_string(statement.line) +
                ": unknown function '" + statement.name + "'";
            return result;
        }
        if (!HasArguments(statement, 4, result.error))
            return result;
        std::string name;
        if (!ReadName(statement, arguments, name, result.error))
            return result;
        StudioPart* part = FindPart(project, name);
        if (!part)
        {
            result.error = "Line " + std::to_string(statement.line) +
                ": no part named '" + name + "'";
            return result;
        }
        glm::vec3 value;
        if (!ReadNumbers(statement, 1, value, variables, result.error))
            return result;

        if (statement.name == "move")
        {
            if (value.x < -10000.0f || value.x > 10000.0f ||
                value.y < -10000.0f || value.y > 10000.0f ||
                value.z < -10000.0f || value.z > 10000.0f)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": position values must be between -10000 and 10000";
                return result;
            }
            part->position = value;
        }
        else if (statement.name == "resize")
        {
            if (value.x <= 0.05f || value.y <= 0.05f || value.z <= 0.05f ||
                value.x > 1000.0f || value.y > 1000.0f || value.z > 1000.0f)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": size values must be between 0.05 and 1000";
                return result;
            }
            part->size = value;
        }
        else if (statement.name == "rotate")
        {
            if (value.x < -36000.0f || value.x > 36000.0f ||
                value.y < -36000.0f || value.y > 36000.0f ||
                value.z < -36000.0f || value.z > 36000.0f)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": rotation values must be between -36000 and 36000";
                return result;
            }
            part->rotation = value;
        }
        else
        {
            if (value.x < 0.0f || value.x > 1.0f ||
                value.y < 0.0f || value.y > 1.0f ||
                value.z < 0.0f || value.z > 1.0f)
            {
                result.error = "Line " + std::to_string(statement.line) +
                    ": color channels must be between 0 and 1";
                return result;
            }
            part->color = value;
        }
    }

    StudioProject validatedProject;
    if (functionToExecute.empty())
    {
        for (const KlyroScriptTouchEvent& event : runtime.touchEvents)
        {
            if (!FindPart(project, event.partName))
            {
                result.error = "Touch event references missing object '" +
                    event.partName + "'";
                return result;
            }
        }
        for (const KlyroScriptUseEvent& event : runtime.useEvents)
        {
            if (!FindPart(project, event.partName))
            {
                result.error = "Use event references missing object '" +
                    event.partName + "'";
                return result;
            }
        }
    }
    if (!StudioProject::FromJson(project.ToJson(), validatedProject, result.error))
    {
        result.error = "Script produced an invalid project: " + result.error;
        return result;
    }

    targetProject = std::move(project);
    runtime.variables = std::move(variables);
    targetRuntime = std::move(runtime);
    result.ok = true;
    return result;
}

}

KlyroScriptResult RunKlyroScript(StudioProject& project,
                                 KlyroScriptRuntime* runtime)
{
    KlyroScriptRuntime localRuntime;
    KlyroScriptRuntime& targetRuntime = runtime ? *runtime : localRuntime;
    return RunKlyroScriptInternal(project, targetRuntime, {});
}

KlyroScriptResult RunKlyroScriptFunction(StudioProject& project,
                                         KlyroScriptRuntime& runtime,
                                         const std::string& functionName)
{
    if (functionName.empty())
    {
        KlyroScriptResult result;
        result.error = "Function name cannot be empty";
        return result;
    }
    return RunKlyroScriptInternal(project, runtime, functionName);
}
