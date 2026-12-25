#pragma once

#include "database.h"

// Everything about a line on one page, as HTML for the screen and for printing. Links to other lines are "line:ID".
QString lineReport(Database &db, qint64 germplasmId);
