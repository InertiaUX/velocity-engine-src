#ifndef VELOCITY_INSPECT_H
#define VELOCITY_INSPECT_H

#include "velocity/job.h"
#include "velocity/config.h"
#include "velocity/error.h"

/* Safe, read-only inspection of untrusted save inputs. Produces a JSON
 * metadata report in the job workspace and registers it as an output artifact.
 * No console/SDK access and no save transformation is performed. */
v_error v_op_inspect(v_job *job, const v_config *cfg);

#endif
