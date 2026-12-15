#ifndef VELOCITY_TRANSFORM_H
#define VELOCITY_TRANSFORM_H

#include "velocity/job.h"
#include "velocity/config.h"
#include "velocity/error.h"

v_error v_op_decrypt(v_job *job, const v_config *cfg);
v_error v_op_encrypt(v_job *job, const v_config *cfg);
v_error v_op_resign(v_job *job, const v_config *cfg);
v_error v_op_reregion(v_job *job, const v_config *cfg);

#endif
