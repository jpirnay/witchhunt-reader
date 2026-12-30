#pragma once

#include <OpdsEntry.h>

#include <string>
#include <vector>

const char* opdsBaseFormatLabel(const OpdsAcquisitionLink& acquisition);
// One for each link. The last one ends in "..." where the entry holds as many as it can (OpdsAcquisition::MAX_LINKS).
std::vector<std::string> buildOpdsFormatSelectionLabels(const std::vector<OpdsAcquisitionLink>& acquisitionLinks,
                                                        const std::string& serverUrl);
