#ifndef MIGRATIONSTEPS_H
#define MIGRATIONSTEPS_H

#include "db/migrationsql.h"

// The schema steps Migrations runs, in order: step N brings the schema from version N - 1 to N.
// Append new steps; never edit existing ones (users' databases may be at any version).
namespace MigrationSteps {

bool toV1Galleries(Sql &s);
bool toV2RatingAndName(Sql &s);
bool toV3AllowUpscale(Sql &s);
bool toV4NoCommasInTags(Sql &s);
bool toV5NormalizedTags(Sql &s);
bool toV6VirtualPath(Sql &s);
bool toV7DigitsLast(Sql &s);
bool toV8UnderscoreIsSpace(Sql &s);
bool toV9Collections(Sql &s);
bool toV10CollectionNameKey(Sql &s);
bool toV11TagGroups(Sql &s);
bool toV12DownloadProfiles(Sql &s);
bool toV13GallerySettings(Sql &s);
bool toV14ManualNames(Sql &s);
bool toV15IgnoredDuplicates(Sql &s);
bool toV16DownloadAttempts(Sql &s);
bool toV17UpdatedAt(Sql &s);
bool toV18HiddenTags(Sql &s);

} // namespace MigrationSteps

#endif // MIGRATIONSTEPS_H
