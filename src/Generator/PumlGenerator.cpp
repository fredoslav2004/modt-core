/*
 * MODT (Modeling Tool)
 * Copyright (C) 2026 Eduard Fekete <modt@eduardfekete.com>
 * 
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "PumlGenerator.hpp"
#include <sstream>
#include <algorithm>
#include <format>
#include <ranges>
#include <set>

namespace Generator {

namespace {

std::string trimLocal(const std::string& s) {
    auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    auto end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string toLowerLocal(std::string value) {
    std::ranges::transform(value, value.begin(), ::tolower);
    return value;
}

std::string stripMatchingQuotesLocal(const std::string& value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

std::map<std::string, size_t> buildActionLabelPositions(const Model::UseCase& uc) {
    std::map<std::string, size_t> positions;

    for (size_t index = 0; index < uc.actions.size(); ++index) {
        const auto& action = uc.actions[index];
        if (!action.label.empty()) {
            positions[action.label] = index;
        }
    }

    for (size_t index = 0; index < uc.actions.size(); ++index) {
        const auto& action = uc.actions[index];
        if (!action.name.empty() && !positions.contains(action.name)) {
            positions[action.name] = index;
        }
    }

    return positions;
}

std::string formatForwardSkipCondition(const std::string& condition) {
    if (condition.empty()) return "optional";
    return "unless " + condition;
}

std::string translateClassStereotype(const std::string& s) {
    if (s == "@sys") return "system";
    if (s == "@user") return "user";
    if (s == "@ext") return "external";
    if (s == "@db") return "database";
    if (s == "@api") return "api";
    return s;
}

std::string normalizeStateToken(const std::string& value) {
    std::string trimmed = trimLocal(value);
    return stripMatchingQuotesLocal(trimmed);
}

bool tryExtractStateValue(const std::string& attrName, const std::string& expression, std::string& out) {
    std::string trimmed = trimLocal(expression);
    if (trimmed.empty()) return false;

    std::string lower = toLowerLocal(trimmed);
    std::string attrLower = toLowerLocal(attrName);
    if (lower.find(attrLower) == std::string::npos) return false;

    size_t eqPos = lower.find("==");
    if (eqPos != std::string::npos) {
        std::string rhs = normalizeStateToken(trimmed.substr(eqPos + 2));
        std::string rhsLower = toLowerLocal(rhs);
        if (rhsLower == "true") {
            out = attrName;
        } else if (rhsLower == "false") {
            out = "Not_" + attrName;
        } else {
            out = rhs;
        }
        return true;
    }

    if (trimmed.starts_with("!")) {
        out = "Not_" + attrName;
        return true;
    }

    std::string compact;
    compact.reserve(lower.size());
    for (char ch : lower) {
        if (!std::isspace(static_cast<unsigned char>(ch))) compact.push_back(ch);
    }

    if (compact == attrLower || compact.ends_with("." + attrLower)) {
        out = attrName;
        return true;
    }

    return false;
}

bool tryExtractQualifiedStateValue(const std::string& className, const std::string& attrName, const std::string& expression, std::string& out) {
    std::string trimmed = trimLocal(expression);
    if (trimmed.empty()) return false;

    std::string lower = toLowerLocal(trimmed);
    std::string qualified = toLowerLocal(className + "." + attrName);
    if (lower.find(qualified) == std::string::npos) return false;

    size_t eqPos = lower.find("==");
    if (eqPos != std::string::npos) {
        std::string rhs = normalizeStateToken(trimmed.substr(eqPos + 2));
        std::string rhsLower = toLowerLocal(rhs);
        if (rhsLower == "true") {
            out = attrName;
        } else if (rhsLower == "false") {
            out = "Not_" + attrName;
        } else {
            out = rhs;
        }
        return true;
    }

    if (trimmed.find('!') != std::string::npos) {
        out = "Not_" + attrName;
        return true;
    }

    out = attrName;
    return true;
}

void appendClassStereotypes(std::stringstream& ss, const Model::Class& cls) {
    if (cls.stereotypes.empty()) return;

    ss << " <<";
    for (size_t i = 0; i < cls.stereotypes.size(); ++i) {
        ss << translateClassStereotype(cls.stereotypes[i]);
        if (i < cls.stereotypes.size() - 1) ss << ", ";
    }
    ss << ">>";
}

bool isLikelyFinalState(const std::string& name) {
    std::string lower = toLowerLocal(name);
    return lower.find("complete") != std::string::npos ||
           lower.find("cancel") != std::string::npos ||
           lower.find("close") != std::string::npos ||
           lower.find("end") != std::string::npos ||
           lower.find("terminate") != std::string::npos;
}

void appendDefaultThemeAndHeaders(std::stringstream& ss, const std::vector<std::string>& pumlHeaders) {
    bool hasTheme = false;
    for (const auto& header : pumlHeaders) {
        if (header.find("!theme") != std::string::npos || header.find("theme ") != std::string::npos) {
            hasTheme = true;
            break;
        }
    }
    if (!hasTheme) {
        ss << "!theme plain\n";
    }
    for (const auto& header : pumlHeaders) {
        ss << header << "\n";
    }
}

bool isAnalysisClass(const Model::Project& project, const std::string& name) {
    return std::ranges::any_of(project.classes, [&](const auto& cls) { return cls.name == name && cls.isAnalysis; });
}

} // namespace

bool PumlGenerator::isClass(const Model::Project& project, const std::string& name) {
    return std::ranges::any_of(project.classes, [&](const auto& cls) { return cls.name == name; });
}

bool PumlGenerator::isUseCase(const Model::Project& project, const std::string& name) {
    return std::ranges::any_of(project.useCases, [&](const auto& uc) { return uc.name == name; });
}

std::string PumlGenerator::generateDesignModel(const Model::Project& project) {
    if (!std::ranges::any_of(project.classes, [](const auto& cls) { return cls.isDesign; })) return "";

    std::stringstream ss;
    ss << "@startuml\n";
    ss << "' PlantUML generated by MODT\n";
    ss << std::format("title Design Model: {}\n", project.title.empty() ? project.name : project.title);
    appendDefaultThemeAndHeaders(ss, project.pumlHeaders);

    for (const auto& cls : project.classes) {
        if (!cls.isDesign) continue;

        ss << std::format("class {}", cls.name);
        appendClassStereotypes(ss, cls);
        ss << " {\n";

        for (const auto& attr : cls.attributes) {
            if (!attr.isDesign) continue;
            ss << std::format("  {}{}{}", attr.visibility, (attr.visibility.empty() ? "" : " "), attr.name);
            if (!attr.type.empty()) ss << std::format(" : {}", attr.type);
            ss << "\n";
        }

        for (const auto& method : cls.methods) {
            if (!method.isDesign) continue;
            std::string sig = method.name + "(";
            for (size_t i = 0; i < method.parameters.size(); ++i) {
                sig += method.parameters[i].name;
                if (!method.parameters[i].type.empty()) sig += ": " + method.parameters[i].type;
                if (i < method.parameters.size() - 1) sig += ", ";
            }
            sig += ")";
            ss << std::format("  {}{}{}\n", method.visibility, (method.visibility.empty() ? "" : " "), sig);
        }
        ss << "}\n";

        if (!cls.baseClass.empty()) {
            ss << std::format("{} <|-- {}\n", cls.baseClass, cls.name);
        }
    }

    for (const auto& en : project.enums) {
        if (!en.isDesign) continue;
        ss << std::format("enum {} {{\n", en.name);
        for (const auto& v : en.values) {
            ss << std::format("  {}\n", v);
        }
        ss << "}\n";
    }

    for (const auto& rel : project.relationships) {
        if (isClass(project, rel.from) && isClass(project, rel.to)) {
            ss << std::format("{} {} {} {} {}", 
                rel.from, 
                (rel.fromLabel.empty() ? "" : std::format("\"{}\"", rel.fromLabel)),
                rel.type,
                (rel.toLabel.empty() ? "" : std::format("\"{}\"", rel.toLabel)),
                rel.to);
            if (!rel.label.empty()) ss << std::format(" : {}", rel.label);
            ss << "\n";
        }
    }

    // Draw relationships to enums used by classes
    std::set<std::pair<std::string, std::string>> classEnumRelations;
    for (const auto& cls : project.classes) {
        if (!cls.isDesign) continue;
        for (const auto& attr : cls.attributes) {
            if (!attr.isDesign) continue;
            for (const auto& en : project.enums) {
                if (!en.isDesign) continue;
                if (attr.type == en.name) {
                    classEnumRelations.insert({cls.name, en.name});
                }
            }
        }
        for (const auto& method : cls.methods) {
            if (!method.isDesign) continue;
            for (const auto& param : method.parameters) {
                for (const auto& en : project.enums) {
                    if (!en.isDesign) continue;
                    if (param.type == en.name) {
                        classEnumRelations.insert({cls.name, en.name});
                    }
                }
            }
            for (const auto& en : project.enums) {
                if (!en.isDesign) continue;
                if (method.returnType == en.name) {
                    classEnumRelations.insert({cls.name, en.name});
                }
            }
        }
    }
    for (const auto& rel : classEnumRelations) {
        ss << std::format("{} ..> {}\n", rel.first, rel.second);
    }

    ss << "@enduml\n";
    return ss.str();
}

std::string PumlGenerator::generateDomainModel(const Model::Project& project) {
    if (!std::ranges::any_of(project.classes, [](const auto& cls) { return cls.isAnalysis; })) return "";

    std::stringstream ss;
    ss << "@startuml\n";
    ss << "' PlantUML generated by MODT\n";
    ss << std::format("title Domain Model: {}\n", project.title.empty() ? project.name : project.title);
    appendDefaultThemeAndHeaders(ss, project.pumlHeaders);

    for (const auto& cls : project.classes) {
        if (!cls.isAnalysis) continue;

        ss << std::format("class {}", cls.name);
        appendClassStereotypes(ss, cls);
        ss << " {\n";
        for (const auto& attr : cls.attributes) {
            if (!attr.isAnalysis) continue;
            ss << std::format("  {}\n", attr.name);
        }
        ss << "}\n";

        if (!cls.baseClass.empty()) {
            ss << std::format("{} <|-- {}\n", cls.baseClass, cls.name);
        }
    }

    for (const auto& en : project.enums) {
        if (!en.isAnalysis) continue;
        ss << std::format("enum {} {{\n", en.name);
        for (const auto& v : en.values) {
            ss << std::format("  {}\n", v);
        }
        ss << "}\n";
    }

    for (const auto& rel : project.relationships) {
        if (isAnalysisClass(project, rel.from) && isAnalysisClass(project, rel.to)) {
            std::string type = rel.type;
            std::string arrow = " >";
            if (type == "-->" || type == "->") {
                type = "--";
                arrow = " >";
            } else if (type == "<--" || type == "<-") {
                type = "--";
                arrow = " <";
            } else if (type == "--") {
                arrow = " >";
            } else {
                arrow = "";
            }

            ss << rel.from << (rel.fromLabel.empty() ? "" : " \"" + rel.fromLabel + "\"") 
               << " " << type << " " 
               << (rel.toLabel.empty() ? "" : "\"" + rel.toLabel + "\" ") << rel.to;
            if (!rel.label.empty()) {
                ss << " : " << rel.label << arrow;
            }
            ss << std::endl;
        }
    }

    // Draw relationships to enums used by classes
    std::set<std::pair<std::string, std::string>> classEnumRelations;
    for (const auto& cls : project.classes) {
        if (!cls.isAnalysis) continue;
        for (const auto& attr : cls.attributes) {
            if (!attr.isAnalysis) continue;
            for (const auto& en : project.enums) {
                if (!en.isAnalysis) continue;
                if (attr.type == en.name) {
                    classEnumRelations.insert({cls.name, en.name});
                }
            }
        }
    }
    for (const auto& rel : classEnumRelations) {
        ss << std::format("{} ..> {}\n", rel.first, rel.second);
    }

    ss << "@enduml" << std::endl;
    return ss.str();
}

std::string PumlGenerator::generateActivityDiagram(const Model::Project& project) {
    if (project.useCases.empty()) return "";

    auto sanitize = [](std::string s) {
        std::replace(s.begin(), s.end(), ' ', '_');
        std::replace(s.begin(), s.end(), '-', '_');
        std::replace(s.begin(), s.end(), '.', '_');
        return s;
    };

    std::stringstream ss;
    ss << "@startuml\n";
    ss << "' PlantUML generated by MODT\n";
    ss << "skinparam MessageAlign center\n";
    ss << std::format("title Activity Diagram: {}\n", project.title.empty() ? project.name : project.title);
    appendDefaultThemeAndHeaders(ss, project.pumlHeaders);

    ss << "start\n";
    if (project.useCases.size() > 1) ss << "split\n";

    for (size_t i = 0; i < project.useCases.size(); ++i) {
        const auto& uc = project.useCases[i];
        
        // Use Actor partition for the entire use case if actor is present
        if (!uc.actor.empty()) {
            ss << std::format("partition \"{}\" {{\n", uc.actor);
        } else {
            ss << std::format("partition \"{}\" {{\n", uc.name);
        }
        
        // Label detection: collect explicit labels and step names that are targets
        std::map<std::string, size_t> labelPositions;
        for (size_t j = 0; j < uc.actions.size(); ++j) {
            if (!uc.actions[j].label.empty()) {
                labelPositions[uc.actions[j].label] = j;
            }
        }
        
        // Also allow jumping to step names (simplified)
        for (size_t j = 0; j < uc.actions.size(); ++j) {
            if (!uc.actions[j].name.empty() && !labelPositions.contains(uc.actions[j].name)) {
                labelPositions[uc.actions[j].name] = j;
            }
        }

        std::string loopStartLabel = "";
        for (size_t j = 0; j < uc.actions.size(); ++j) {
            if (!uc.actions[j].gotoLabel.empty()) {
                std::string target = uc.actions[j].gotoLabel;
                if (target != "end" && labelPositions.contains(target) && labelPositions[target] <= j) {
                    if (loopStartLabel.empty()) loopStartLabel = target;
                }
            }
        }

        std::string currentAltCond = "";
        bool inAlt = false;
        bool altBlockHasLoopBack = false;
        int forwardAltTargetIndex = -1;

        for (size_t j = 0; j < uc.actions.size(); ++j) {
            const auto& action = uc.actions[j];

            if (forwardAltTargetIndex == static_cast<int>(j)) {
                ss << "    endif\n";
                forwardAltTargetIndex = -1;
            }
            
            if (!loopStartLabel.empty() && (action.label == loopStartLabel || action.name == loopStartLabel)) {
                ss << "    repeat\n";
            }

            // Check if this step is a target for any jump
            bool isTarget = false;
            for (const auto& a : uc.actions) {
                if (a.gotoLabel == action.label && !action.label.empty()) isTarget = true;
                if (a.gotoLabel == action.name) isTarget = true;
            }

            if (!action.label.empty()) {
                ss << std::format("    label {}_{}\n", sanitize(uc.name), sanitize(action.label));
            } else if (isTarget) {
                ss << std::format("    label {}_{}\n", sanitize(uc.name), sanitize(action.name));
            }

            if (action.isAlternative) {
                int targetIndex = -1;
                if (!action.gotoLabel.empty() && labelPositions.contains(action.gotoLabel)) {
                    targetIndex = static_cast<int>(labelPositions[action.gotoLabel]);
                }

                if (targetIndex > static_cast<int>(j)) {
                    ss << "    if (" << (action.condition.empty() ? "alternative" : action.condition) << ") then (yes)\n";
                    ss << "    else (no)\n";
                    forwardAltTargetIndex = targetIndex;
                    continue;
                }

                if (!inAlt) {
                    ss << "    if (" << (action.condition.empty() ? "alternative" : action.condition) << ") then (yes)\n";
                    inAlt = true;
                    currentAltCond = action.condition;
                    altBlockHasLoopBack = false;
                } else if (!action.condition.empty() && action.condition != currentAltCond) {
                    ss << "    elseif (" << action.condition << ") then (yes)\n";
                    currentAltCond = action.condition;
                }

                if (!action.gotoLabel.empty()) {
                    if (!loopStartLabel.empty() && action.gotoLabel == loopStartLabel) {
                        altBlockHasLoopBack = true;
                        ss << "      repeat while ()\n";
                    } else if (action.gotoLabel == "end") {
                        ss << "      stop\n";
                    } else {
                        ss << std::format("      goto {}_{}\n", sanitize(uc.name), sanitize(action.gotoLabel));
                    }
                } else {
                    ss << std::format("      :{};\n", action.name.empty() || action.name == ":" || action.name == " " ? "skip" : action.name);
                }
            } else {
                if (inAlt) {
                    ss << "    else (no)\n    endif\n";
                    inAlt = false;
                    currentAltCond = "";
                    altBlockHasLoopBack = false;
                }

                if (!action.gotoLabel.empty()) {
                    if (!loopStartLabel.empty() && action.gotoLabel == loopStartLabel) {
                        ss << (forwardAltTargetIndex >= 0 ? "      repeat while ()\n" : "    repeat while ()\n");
                    } else if (action.gotoLabel == "end") {
                        ss << (forwardAltTargetIndex >= 0 ? "      stop\n" : "    stop\n");
                    } else {
                        ss << std::format("{}goto {}_{}\n", forwardAltTargetIndex >= 0 ? "      " : "    ", sanitize(uc.name), sanitize(action.gotoLabel));
                    }
                } else {
                    ss << std::format("{}:{};\n", forwardAltTargetIndex >= 0 ? "      " : "    ", action.name.empty() || action.name == ":" || action.name == " " ? "skip" : action.name);
                }
            }
        }

        if (forwardAltTargetIndex >= 0) {
            ss << "    endif\n";
        }
        
        if (inAlt) {
            if (altBlockHasLoopBack) {
                ss << "    else (no)\n      break\n    endif\n";
                ss << "    repeat while ()\n";
            } else {
                ss << "    else (no)\n    endif\n";
            }
        }

        ss << std::format("    label {}_{}\n", sanitize(uc.name), "end");
        ss << "}\n";
        if (i < project.useCases.size() - 1) ss << "split again\n";
    }

    if (project.useCases.size() > 1) ss << "endsplit\n";
    ss << "stop\n";
    ss << "@enduml\n";
    return ss.str();
}

std::map<std::string, std::string> PumlGenerator::generateSystemSequenceDiagrams(const Model::Project& project) {
    std::map<std::string, std::string> diagrams;
    if (project.useCases.empty()) return diagrams;

    for (const auto& uc : project.useCases) {
        std::stringstream ss;
        ss << "@startuml\n";
        ss << std::format("title System Sequence Diagram: {}\n", uc.name);
        appendDefaultThemeAndHeaders(ss, project.pumlHeaders);
        
        std::string actor = uc.actor.empty() ? "User" : translateStereotype(uc.actor);
        std::string actorAlias = "Actor";
        ss << std::format("actor \"{}\" as {}\n", actor, actorAlias);
        ss << "participant \"system\" as System\n";

        const auto labelPositions = buildActionLabelPositions(uc);

        struct ForwardSkipRegion {
            size_t targetIndex;
            std::string condition;
            bool opened = false;
            bool resumeSystemHasControl = false;
        };

        ss << "\n";
        bool inAlt = false;
        std::string currentAltCond = "";
        bool systemHasControl = false;
        std::optional<ForwardSkipRegion> forwardSkipRegion;

        for (size_t index = 0; index < uc.actions.size(); ++index) {
            const auto& action = uc.actions[index];
            if (forwardSkipRegion && index == forwardSkipRegion->targetIndex) {
                if (forwardSkipRegion->opened) {
                    ss << "end\n";
                }
                systemHasControl = forwardSkipRegion->resumeSystemHasControl;
                forwardSkipRegion.reset();
            }

            std::string nl = action.name; std::ranges::transform(nl, nl.begin(), ::tolower);
            bool isResp = (!action.target.empty() && (action.target == "@user" || action.target == "@actor" || action.target == "@me")) ||
                          ((action.target.empty() || action.target == "@sys") && 
                           (nl.starts_with("show") || nl.starts_with("display") || nl.starts_with("output") || 
                            nl.find("message") != std::string::npos || nl.find("error") != std::string::npos || nl.find("success") != std::string::npos));

            bool startsForwardSkip = action.isAlternative && !action.gotoLabel.empty() &&
                                     labelPositions.contains(action.gotoLabel) &&
                                     labelPositions.at(action.gotoLabel) > index;

            if (startsForwardSkip) {
                forwardSkipRegion = ForwardSkipRegion{labelPositions.at(action.gotoLabel), action.condition, false, systemHasControl};
                ss << std::format("opt {}\n", formatForwardSkipCondition(forwardSkipRegion->condition));
                forwardSkipRegion->opened = true;
                continue;
            }

            if (action.isAlternative) {
                std::string cond = action.condition;
                if (!inAlt) {
                    if (cond.empty()) cond = "condition";
                    ss << std::format("alt {}\n", cond);
                    inAlt = true;
                    currentAltCond = cond;
                } else {
                    if (cond.empty()) cond = "alternative";
                    ss << std::format("else {}\n", cond);
                    currentAltCond = cond;
                }
            }

            if (!action.gotoLabel.empty()) continue; 
            if (action.isAlternative && action.name.empty()) continue; 

            // If we have a message and we are NOT alternative, but we were inAlt, check if we should end
            if (!action.isAlternative && inAlt) {
                 // Heuristic: If this is a response or a call, but not an alt, we might be outside.
                 // However, many users put steps inside the branch without braces.
                 // In our Case, "Show Error" follows "alt invalid" and "Success" follows "else valid".
            }

            std::string from = actorAlias, to = "System";
            bool shouldEmit = true;
            if (isResp) {
                from = "System"; to = actorAlias;
                systemHasControl = false;
            } else if (!action.target.empty() && action.target != "@sys") {
                if (!systemHasControl) {
                    from = actorAlias;
                    to = "System";
                    systemHasControl = true;
                } else {
                    shouldEmit = false;
                }
                systemHasControl = true;
            } else if (action.target == "@sys") {
                if (systemHasControl) {
                    shouldEmit = false;
                } else {
                    from = actorAlias;
                    to = "System";
                }
                systemHasControl = true;
            } else if (action.target.empty()) {
                if (systemHasControl) {
                    from = "System";
                    to = actorAlias;
                    systemHasControl = false;
                } else {
                    from = actorAlias;
                    to = "System";
                }
            }

            if (!shouldEmit) continue;

            if (forwardSkipRegion && index < forwardSkipRegion->targetIndex && !forwardSkipRegion->opened) {
                ss << std::format("opt {}\n", formatForwardSkipCondition(forwardSkipRegion->condition));
                forwardSkipRegion->opened = true;
            }

            ss << std::format("{} -> {} : {}", from, to, action.name);
            if (!action.parameters.empty()) {
                ss << "(";
                for (size_t j = 0; j < action.parameters.size(); ++j) {
                    ss << action.parameters[j].name << (j < action.parameters.size() - 1 ? ", " : "");
                }
                ss << ")";
            }
            ss << "\n";
        }
        if (forwardSkipRegion && forwardSkipRegion->opened) ss << "end\n";
        if (inAlt) ss << "end\n";

        ss << "@enduml\n";
        diagrams[uc.name] = ss.str();
    }

    return diagrams;
}

std::map<std::string, std::string> PumlGenerator::generateSequenceDiagrams(const Model::Project& project) {
    std::map<std::string, std::string> diagrams;
    if (project.useCases.empty()) return diagrams;

    for (const auto& uc : project.useCases) {
        std::stringstream ss;
        ss << "@startuml\n";
        ss << std::format("title Sequence Diagram: {}\n", uc.name);
        appendDefaultThemeAndHeaders(ss, project.pumlHeaders);

        std::string actor = uc.actor.empty() ? "User" : translateStereotype(uc.actor);
        std::string actorAlias = "Actor";
        ss << std::format("actor \"{}\" as {}\n", actor, actorAlias);

        const auto labelPositions = buildActionLabelPositions(uc);

        std::set<std::string> participants;

        struct ForwardSkipRegion {
            size_t targetIndex;
            std::string condition;
            bool opened = false;
            std::string resumeParticipant;
        };

        auto getAlias = [](const std::string& name) {
            std::string alias = name;
            if (alias.empty()) return std::string("Unknown");
            if (alias[0] == '@') alias = alias.substr(1);
            std::replace(alias.begin(), alias.end(), ' ', '_');
            return alias;
        };

        auto resolveTarget = [&](const std::string& target) {
            if (target == "@user" || target == "@actor" || target == "@me") return actorAlias;
            return getAlias(target);
        };

        auto appendParameters = [&](const std::vector<Model::Attribute>& parameters) {
            if (parameters.empty()) return std::string();

            std::stringstream params;
            params << "(";
            for (size_t j = 0; j < parameters.size(); ++j) {
                params << parameters[j].name << (j < parameters.size() - 1 ? ", " : "");
            }
            params << ")";
            return params.str();
        };

        for (const auto& action : uc.actions) {
            if (action.target.empty() || action.target == "@sys" || action.target == "@user" || action.target == "@actor" || action.target == "@me") continue;
            std::string tAlias = getAlias(action.target);
            if (!participants.contains(tAlias) && tAlias != actorAlias) {
                ss << std::format("participant \"{}\" as {}\n", translateStereotype(action.target), tAlias);
                participants.insert(tAlias);
            }
        }

        ss << "\n";
        bool inAlt = false;
        std::string currentAltCond = "";
        std::string currentParticipant = actorAlias;
        std::optional<ForwardSkipRegion> forwardSkipRegion;

        for (size_t index = 0; index < uc.actions.size(); ++index) {
            const auto& action = uc.actions[index];
            if (forwardSkipRegion && index == forwardSkipRegion->targetIndex) {
                if (forwardSkipRegion->opened) {
                    ss << "end\n";
                }
                currentParticipant = forwardSkipRegion->resumeParticipant;
                forwardSkipRegion.reset();
            }

            std::string nl = action.name;
            std::ranges::transform(nl, nl.begin(), ::tolower);
            bool isResp = (!action.target.empty() && (action.target == "@user" || action.target == "@actor" || action.target == "@me")) ||
                          ((action.target.empty() || action.target == "@sys") &&
                           (nl.starts_with("show") || nl.starts_with("display") || nl.starts_with("output") ||
                            nl.find("message") != std::string::npos || nl.find("error") != std::string::npos || nl.find("success") != std::string::npos ||
                            nl.starts_with("confirm") || nl.starts_with("publish") || nl.starts_with("send")));

            bool startsForwardSkip = action.isAlternative && !action.gotoLabel.empty() &&
                                     labelPositions.contains(action.gotoLabel) &&
                                     labelPositions.at(action.gotoLabel) > index;

            if (startsForwardSkip) {
                forwardSkipRegion = ForwardSkipRegion{labelPositions.at(action.gotoLabel), action.condition, false, currentParticipant};
                continue;
            }

            if (action.isAlternative) {
                std::string cond = action.condition;
                if (!inAlt) {
                    if (cond.empty()) cond = "condition";
                    ss << std::format("alt {}\n", cond);
                    inAlt = true;
                    currentAltCond = cond;
                } else {
                    if (cond.empty()) cond = "alternative";
                    ss << std::format("else {}\n", cond);
                    currentAltCond = cond;
                }
            }

            if (action.gotoLabel.empty() == false) continue;
            if (action.isAlternative && action.name.empty()) continue;

            if (forwardSkipRegion && index < forwardSkipRegion->targetIndex && !forwardSkipRegion->opened) {
                ss << std::format("opt {}\n", formatForwardSkipCondition(forwardSkipRegion->condition));
                forwardSkipRegion->opened = true;
            }

            std::string label = action.name + appendParameters(action.parameters);
            if (isResp) {
                ss << std::format("{} -> {} : {}\n", currentParticipant, actorAlias, label);
                currentParticipant = actorAlias;
            } else if (!action.target.empty() && action.target != "@sys") {
                std::string to = resolveTarget(action.target);
                ss << std::format("{} -> {} : {}\n", currentParticipant, to, label);
                currentParticipant = to;
            } else if (action.target == "@sys") {
                ss << std::format("note over {} : {}\n", currentParticipant, label);
            } else if (action.target.empty()) {
                ss << std::format("note over {} : {}\n", currentParticipant, label);
            }
        }
        if (forwardSkipRegion && forwardSkipRegion->opened) ss << "end\n";
        if (inAlt) ss << "end\n";

        ss << "@enduml\n";
        diagrams[uc.name] = ss.str();
    }

    return diagrams;
}

std::map<std::string, std::string> PumlGenerator::generateStateMachineDiagrams(const Model::Project& project) {
    std::map<std::string, std::string> diagrams;
    
    for (const auto& cls : project.classes) {
        std::vector<std::string> stateAttributes;
        for (const auto& attr : cls.attributes) {
            if (attr.metadata.contains("state") || attr.metadata.contains("State")) {
                stateAttributes.push_back(attr.name);
            }
        }

        if (stateAttributes.empty()) continue;

        std::stringstream ss;
        ss << "@startuml\n";
        ss << std::format("title State Machine: {}\n", cls.name);
        appendDefaultThemeAndHeaders(ss, project.pumlHeaders);
        
        struct Trans { std::string from, to, trigger; };
        std::vector<Trans> transitions;
        std::set<std::string> allStates;
        std::set<std::string> hasIncoming;
        std::map<std::string, std::string> initialStates; // attr -> initial state

        // Check for forced initial states for each attribute
        for (const auto& attr : cls.attributes) {
            if (stateAttributes.end() != std::ranges::find(stateAttributes, attr.name)) {
                if (attr.metadata.contains("initial") || attr.metadata.contains("Initial")) {
                    std::string val = normalizeStateToken(attr.metadata.contains("initial") ? attr.metadata.at("initial") : attr.metadata.at("Initial"));
                    std::string valLower = toLowerLocal(val);
                    if (valLower == "false") {
                        initialStates[attr.name] = "Not_" + attr.name;
                    } else if (valLower == "true") {
                        initialStates[attr.name] = attr.name;
                    } else {
                        initialStates[attr.name] = val;
                    }
                    allStates.insert(initialStates[attr.name]);
                }
            }
        }

        for (const auto& uc : project.useCases) {
            std::string fromState = "";
            std::string toState = "";
            std::string matchingAttr = "";
            
            for (const auto& pre : uc.preconditions) {
                for (const auto& attr : stateAttributes) {
                    if (tryExtractQualifiedStateValue(cls.name, attr, pre, fromState)) {
                        break;
                    }
                }
                if (!fromState.empty()) break;
            }
            for (const auto& post : uc.postconditions) {
                for (const auto& attr : stateAttributes) {
                    if (tryExtractQualifiedStateValue(cls.name, attr, post, toState)) {
                        matchingAttr = attr;
                        break;
                    }
                }
                if (!toState.empty()) break;
            }

            if (!toState.empty()) {
                std::string finalFrom;
                if (fromState.empty()) {
                    std::string initialState = "";
                    if (!matchingAttr.empty() && initialStates.contains(matchingAttr)) {
                        initialState = initialStates.at(matchingAttr);
                    }
                    if (!initialState.empty() && toState != initialState) {
                        finalFrom = initialState;
                    } else {
                        finalFrom = "[*]";
                    }
                } else {
                    finalFrom = fromState;
                }
                transitions.push_back({finalFrom, toState, uc.name});
                allStates.insert(finalFrom);
                allStates.insert(toState);
                hasIncoming.insert(toState);
            }
        }

        for (const auto& method : cls.methods) {
            for (const auto& eff : method.effects) {
                std::string trigger = method.name;
                if (!eff.trigger.empty()) trigger += " (" + eff.trigger + ")";
                bool isToggle = eff.value == "!" + eff.variable || eff.value == "!State" || eff.value == "!state";

                std::string fromVal;
                
                // First, check if preconditions mention other state variables (takes precedence)
                for (const auto& pre : method.preconditions) {
                    for (const auto& attr : stateAttributes) {
                        if (attr != eff.variable) {  // Different variable
                            if (tryExtractStateValue(attr, pre, fromVal)) {
                                break;
                            }
                        }
                    }
                    if (!fromVal.empty()) break;
                }
                
                // If no other state variable in preconditions, check explicit fromValue
                if (fromVal.empty() && !eff.fromValue.empty()) {
                    std::string fromValue = normalizeStateToken(eff.fromValue);
                    std::string fromValueLower = toLowerLocal(fromValue);
                    if (fromValueLower == "true") fromVal = eff.variable;
                    else if (fromValueLower == "false") fromVal = "Not_" + eff.variable;
                    else if (eff.fromValue.starts_with("!")) fromVal = "Not_" + eff.fromValue.substr(1);
                    else fromVal = fromValue;
                } else if (fromVal.empty()) {
                    // Check if precondition mentions THIS variable
                    for (const auto& pre : method.preconditions) {
                        if (tryExtractStateValue(eff.variable, pre, fromVal)) {
                            break;
                        }
                    }
                }

                auto resolveVal = [&](const std::string& val) {
                    std::string normalized = normalizeStateToken(val);
                    std::string normalizedLower = toLowerLocal(normalized);
                    if (normalizedLower == "true") return eff.variable;
                    if (normalizedLower == "false") return std::string("Not_") + eff.variable;
                    if (normalized.starts_with("!")) {
                        std::string var = normalized.substr(1);
                        if (var == "State" || var == "state") var = eff.variable;
                        return std::string("Not_") + var;
                    }
                    return normalized;
                };

                std::string toVal;
                if (isToggle) {
                    toVal = (fromVal == eff.variable) ? "Not_" + eff.variable : eff.variable;
                } else {
                    toVal = resolveVal(eff.value);
                }

                if (fromVal.empty()) {
                    if (isToggle) {
                        transitions.push_back({eff.variable, "Not_" + eff.variable, trigger});
                        transitions.push_back({"Not_" + eff.variable, eff.variable, trigger});
                        allStates.insert(eff.variable);
                        allStates.insert("Not_" + eff.variable);
                        hasIncoming.insert(eff.variable);
                        hasIncoming.insert("Not_" + eff.variable);
                        continue;
                    }

                    // Let's resolve the source states
                    const Model::Attribute* targetAttr = nullptr;
                    for (const auto& attr : cls.attributes) {
                        if (attr.name == eff.variable) {
                            targetAttr = &attr;
                            break;
                        }
                    }
                    const Model::Enum* targetEnum = nullptr;
                    if (targetAttr) {
                        for (const auto& en : project.enums) {
                            if (en.name == targetAttr->type) {
                                targetEnum = &en;
                                break;
                            }
                        }
                    }

                    std::vector<std::string> sourceStates;
                    if (targetEnum) {
                        for (const auto& val : targetEnum->values) {
                            if (val != toVal && !isLikelyFinalState(val)) {
                                sourceStates.push_back(val);
                            }
                        }
                    } else {
                        std::string initialState = "";
                        if (initialStates.contains(eff.variable)) {
                            initialState = initialStates.at(eff.variable);
                        }
                        if (!initialState.empty() && initialState != toVal) {
                            sourceStates.push_back(initialState);
                        } else {
                            if (toVal == "true" || toVal == "false" || toVal.starts_with("Not_")) {
                                sourceStates.push_back(toVal == "true" ? "Not_" + eff.variable : eff.variable);
                            } else {
                                sourceStates.push_back("[*]");
                            }
                        }
                    }

                    for (const auto& src : sourceStates) {
                        transitions.push_back({src, toVal, trigger});
                        allStates.insert(src);
                        allStates.insert(toVal);
                        hasIncoming.insert(toVal);
                    }
                } else {
                    transitions.push_back({fromVal, toVal, trigger});
                    allStates.insert(fromVal);
                    allStates.insert(toVal);
                    hasIncoming.insert(toVal);
                }
            }
        }

        // Declare the states actually used by the model
        for (const auto& stateName : allStates) {
            if (stateName == "Initial" || stateName == "[*]" || stateName == "status" || stateName.empty()) continue;
            ss << std::format("state {}\n", stateName);
        }
        ss << "\n";

        // Determine initial state: use the first attribute's initial state if specified
        std::string defaultInitialState = "";
        if (!initialStates.empty()) {
            defaultInitialState = initialStates.begin()->second;
        } else if (!stateAttributes.empty()) {
            defaultInitialState = stateAttributes[0];
        }

        if (!defaultInitialState.empty()) {
            // Check if there is already a transition from [*] to defaultInitialState
            bool hasInitialTransition = false;
            for (const auto& t : transitions) {
                if (t.from == "[*]" && t.to == defaultInitialState) {
                    hasInitialTransition = true;
                    break;
                }
            }
            if (!hasInitialTransition) {
                ss << std::format("[*] --> {}\n", defaultInitialState);
            }
        }

        for (const auto& t : transitions) {
            if (t.from == "status") continue; // safety filter
            ss << std::format("{} --> {} : {}\n", t.from, t.to, t.trigger);
        }

        // Add transitions to final state [*] for states that have no outgoing transitions
        for (const auto& stateName : allStates) {
            if (stateName == "Initial" || stateName == "[*]" || stateName == "status" || stateName.empty()) continue;
            
            bool hasOutgoing = false;
            for (const auto& t : transitions) {
                if (t.from == stateName) {
                    hasOutgoing = true;
                    break;
                }
            }
            
            if (!hasOutgoing) {
                ss << std::format("{} --> [*]\n", stateName);
            }
        }

        ss << "@enduml\n";
        diagrams[cls.name] = ss.str();
    }
    
    return diagrams;
}

bool PumlGenerator::isActor(const Model::Class& cls) {
    return std::ranges::any_of(cls.stereotypes, [](const auto& s) {
        std::string slower = s;
        std::ranges::transform(slower, slower.begin(), ::tolower);
        return slower == "actor";
    });
}

std::string PumlGenerator::translateStereotype(const std::string& s) {
    if (s == "@sys") return "system";
    if (s == "@user") return "user";
    if (s == "@ext") return "external";
    if (s == "@db") return "database";
    if (s == "@api") return "api";
    return s;
}

} // namespace Generator
