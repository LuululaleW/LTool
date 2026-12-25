// app/src/main/jni/Tool/FieldPatches.h
#pragma once
#include "Tool/Core/Native.h"
#include <cstdint>
#include <map>
#include <string>

namespace FieldPatches {
using Values = std::map<FieldInfo *, Core::Json>;
void Apply(Il2CppObject *object, Values values, bool allInstances);
void ApplyForClass(Il2CppClass *klass, Il2CppObject *instance, Values values, bool allInstances);
void UpdateOrApplySingle(Il2CppClass *klass, FieldInfo *field, const Core::Json &value, bool allInstances,
                         Il2CppObject *instance = nullptr);
void RestoreByField(Il2CppClass *klass, FieldInfo *field, bool allInstances);
void Restore(uint64_t id);
void RestoreAll();
void RestoreAllOnMain();
void Tick();
void Poll();
void Draw();
bool Busy();
bool Active();
Core::Json StatusJson();
} // namespace FieldPatches
