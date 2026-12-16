// core/src/fileop_p.h -- shared between fileop.cpp and archiveops.cpp.
#pragma once

#include <QString>

namespace anyfile::detail {

QString partName(const QString &fileName);

}  // namespace anyfile::detail
