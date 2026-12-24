#pragma once

#include "algorithm_inbox.hpp"

namespace dillen::kernel {

class FrozenRuntimeCatalog;

struct ContextCallPayload
{
    ContextProgramId program;
    MechanismValue subject;
    MechanismValue::List roles;
    MechanismValue::Object inputs;
    bool admitted = false;
};

MechanismValue EncodeContextCall(const ContextCallPayload& call);
bool DecodeContextCall(const MechanismValue& value, ContextCallPayload& call);
bool ValidateContextCall(const ScheduledAlgorithmEvent& event, const FrozenRuntimeCatalog& catalog);

}
