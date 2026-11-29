#pragma once
#include <windows.h>

// Test-only sequencing: never install a filter if interface negotiation failed.
template<class Query,class Add> HRESULT RequireSourceFilter(Query query,Add add) {
    const HRESULT result=query();
    if(FAILED(result))return result;
    return add();
}
