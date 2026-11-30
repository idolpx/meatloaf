#if defined(BUILD_IEC)

#include "ide64_dos.h"
#include "../../../../../include/cbm_defines.h"

bool Ide64Dos::cmdChangePartition(const std::string& command)
{
    return partitionFromCommand(command);
}

void Ide64Dos::cmdGetPartitionInfo()
{
    m_host.dosSetStatus(ST_SYNTAX_INVALID);
}

#endif
