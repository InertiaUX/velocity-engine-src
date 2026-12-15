#ifndef VELOCITY_VALIDATE_H
#define VELOCITY_VALIDATE_H

#include "velocity/job.h"
#include "velocity/config.h"
#include "velocity/error.h"

/* Host-side integrity checks. Produces validate-report.json.
 * Does not decrypt, mount, or claim playability. */
v_error v_op_validate(v_job *job, const v_config *cfg);

#endif
