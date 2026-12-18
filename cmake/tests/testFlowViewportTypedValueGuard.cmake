#
# Copyright 2026 Autodesk
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#

# Source guard for lib/flowViewport: a schema accessor may return a null data
# source even when its schema is defined, so its result must not be
# dereferenced directly, as in schema.GetFoo()->GetTypedValue(0). Use
# Fvp::GetTypedValueOrDefault instead. A dereference is only accepted when the line
# just before it null-checks the same accessor.

cmake_minimum_required(VERSION 3.21)

set(_accessor_regex "Get[A-Za-z0-9_]+\\([^)]*\\)")
set(_violation_regex "${_accessor_regex}->GetTypedValue")

# Sets out_var to the list of "<line number>: <line>" violations in text.
function(find_violations text out_var)
    # Characters that would otherwise split or group the list elements.
    string(REPLACE ";" "<semicolon>" text "${text}")
    string(REPLACE "[" "<lbracket>" text "${text}")
    string(REPLACE "]" "<rbracket>" text "${text}")
    string(REPLACE "\n" ";" lines "${text}")

    set(violations)
    set(previous_line "")
    set(line_number 0)
    foreach(line IN LISTS lines)
        math(EXPR line_number "${line_number} + 1")
        string(REGEX MATCHALL "${_violation_regex}" matches "${line}")
        foreach(match IN LISTS matches)
            string(REGEX MATCH "${_accessor_regex}" accessor "${match}")
            string(FIND "${previous_line}" "${accessor}" found)
            if(found EQUAL -1)
                string(STRIP "${line}" stripped)
                list(APPEND violations "${line_number}: ${stripped}")
            endif()
        endforeach()
        set(previous_line "${line}")
    endforeach()
    set(${out_var} "${violations}" PARENT_SCOPE)
endfunction()

function(expect_violation_count text expected)
    find_violations("${text}" violations)
    list(LENGTH violations count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR
            "Expected ${expected} violation(s) in:\n${text}\ngot ${count}: ${violations}")
    endif()
endfunction()

# The guard itself.
expect_violation_count("auto p = schema.GetPaths()->GetTypedValue(0)[0];" 1)
expect_violation_count("auto i = s.GetElement(i)->GetTypedValue(0);" 1)
expect_violation_count("x(); auto p = schema.GetPaths()->GetTypedValue(0);" 1)
expect_violation_count("if (schema.GetPaths()) {\n    auto p = schema.GetPaths()->GetTypedValue(0);" 0)
expect_violation_count("if (schema.GetMask()) {\n    auto p = schema.GetPaths()->GetTypedValue(0);" 1)
expect_violation_count("auto p = Fvp::GetTypedValueOrDefault(schema.GetPaths());" 0)
expect_violation_count("auto ds = schema.GetPaths();\nif (ds) { ds->GetTypedValue(0); }" 0)

# The flowViewport sources.
get_filename_component(_flow_viewport_dir
    "${CMAKE_CURRENT_LIST_DIR}/../../lib/flowViewport" ABSOLUTE)
file(GLOB_RECURSE _sources
    "${_flow_viewport_dir}/*.cpp" "${_flow_viewport_dir}/*.h")
if(NOT _sources)
    message(FATAL_ERROR "No sources found under ${_flow_viewport_dir}")
endif()

set(_report "")
foreach(source IN LISTS _sources)
    file(READ "${source}" contents)
    find_violations("${contents}" violations)
    file(RELATIVE_PATH relative "${_flow_viewport_dir}" "${source}")
    foreach(violation IN LISTS violations)
        string(APPEND _report "\n  ${relative}:${violation}")
    endforeach()
endforeach()

if(_report)
    string(REPLACE "<semicolon>" ";" _report "${_report}")
    string(REPLACE "<lbracket>" "[" _report "${_report}")
    string(REPLACE "<rbracket>" "]" _report "${_report}")
    message(FATAL_ERROR
        "Unchecked schema accessor dereference(s), use Fvp::GetTypedValueOrDefault:${_report}")
endif()
