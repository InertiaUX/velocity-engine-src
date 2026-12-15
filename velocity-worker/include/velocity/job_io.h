#ifndef VELOCITY_JOB_IO_H
#define VELOCITY_JOB_IO_H

#include <stdio.h>
#include "velocity/job.h"
#include "velocity/error.h"

/* Read a job request from JSON. Unknown fields are ignored; required fields
 * (platform, operation, at least one input) are validated here. */
v_error v_job_from_json(const char *text, size_t len, v_job *job, char *err, size_t err_sz);

/* Write the full job state/result as JSON to an open stream. */
void v_job_to_json(FILE *out, const v_job *job);

#endif
