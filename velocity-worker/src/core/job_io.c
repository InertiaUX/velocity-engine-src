#include "velocity/job_io.h"
#include "velocity/json.h"
#include "velocity/version.h"
#include <string.h>
#include <stdlib.h>

static void copy_field(char *dst, size_t dst_sz, const char *src) {
    if (!src) return;
    snprintf(dst, dst_sz, "%s", src);
}

static v_error bad(const char *msg, const char *detail) {
    v_error err;
    v_error_set(&err, VERR_INVALID_JOB, msg, detail);
    return err;
}

v_error v_job_from_json(const char *text, size_t len, v_job *job, char *err, size_t err_sz) {
    if (!job) return bad("job output is null", NULL);
    v_job_init(job);

    vjson *root = vjson_parse(text, len, err, err_sz);
    if (!root) return bad("invalid JSON job request", err && err_sz ? err : NULL);
    if (root->type != VJ_OBJECT) {
        vjson_free(root);
        return bad("job request must be a JSON object", NULL);
    }

    const char *v;
    if ((v = vjson_string(vjson_get(root, "job_id")))) copy_field(job->job_id, sizeof(job->job_id), v);
    if ((v = vjson_string(vjson_get(root, "contract_version")))) {
        copy_field(job->contract_version, sizeof(job->contract_version), v);
    }
    if ((v = vjson_string(vjson_get(root, "platform")))) copy_field(job->platform, sizeof(job->platform), v);
    if ((v = vjson_string(vjson_get(root, "operation")))) copy_field(job->operation, sizeof(job->operation), v);

    long timeout = vjson_int(vjson_get(root, "timeout_seconds"), 0);
    if (timeout > 0 && timeout < 86400) job->timeout_seconds = (unsigned int)timeout;

    vjson *inputs = vjson_get(root, "inputs");
    if (!inputs || inputs->type != VJ_ARRAY || vjson_array_len(inputs) == 0) {
        vjson_free(root);
        return bad("job request must include at least one input", NULL);
    }
    for (size_t i = 0; i < vjson_array_len(inputs); ++i) {
        vjson *in = vjson_array_at(inputs, i);
        if (!in || in->type != VJ_OBJECT) {
            vjson_free(root);
            return bad("each input must be an object", NULL);
        }
        v_artifact a;
        memset(&a, 0, sizeof(a));
        const char *id = vjson_string(vjson_get(in, "id"));
        const char *uri = vjson_string(vjson_get(in, "uri"));
        const char *lp = vjson_string(vjson_get(in, "local_path"));
        const char *mt = vjson_string(vjson_get(in, "media_type"));
        copy_field(a.id, sizeof(a.id), id ? id : "input");
        copy_field(a.uri, sizeof(a.uri), uri ? uri : "");
        copy_field(a.local_path, sizeof(a.local_path), lp ? lp : "");
        copy_field(a.media_type, sizeof(a.media_type), mt ? mt : "application/octet-stream");
        a.role = V_ARTIFACT_INPUT;
        if (!lp || !*lp) {
            vjson_free(root);
            return bad("each input requires local_path", a.id);
        }
        if (v_artifact_list_add(&job->inputs, &a) != 0) {
            vjson_free(root);
            return bad("too many input artifacts", a.id);
        }
    }

    vjson *options = vjson_get(root, "options");
    if (options && options->type == VJ_OBJECT) {
        for (size_t i = 0; i < options->as.object.count; ++i) {
            const char *key = options->as.object.keys[i];
            vjson *val = options->as.object.values[i];
            const char *s = NULL;
            char numbuf[32];
            if (val->type == VJ_STRING) s = val->as.string.data;
            else if (val->type == VJ_BOOL) s = val->as.boolean ? "true" : "false";
            else if (val->type == VJ_NUMBER) {
                snprintf(numbuf, sizeof(numbuf), "%ld", (long)val->as.number);
                s = numbuf;
            }
            if (s && v_job_add_option(job, key, s) != 0) {
                vjson_free(root);
                return bad("too many job options", key);
            }
        }
    }

    vjson_free(root);
    if (job->platform[0] == '\0') return bad("platform is required", NULL);
    if (job->operation[0] == '\0') return bad("operation is required", NULL);
    return (v_error){ VERR_OK, {0}, {0} };
}

static void write_error(FILE *out, const v_error *err) {
    fputs("{\"code\": ", out);
    vjson_write_string(out, v_error_code_name(err->code));
    fputs(", \"message\": ", out);
    vjson_write_string(out, err->message);
    fputs(", \"detail\": ", out);
    vjson_write_string(out, err->detail[0] ? err->detail : NULL);
    fputs("}", out);
}

void v_job_to_json(FILE *out, const v_job *job) {
    if (!out || !job) return;
    fprintf(out, "{\n");
    fprintf(out, "  \"job_id\": "); vjson_write_string(out, job->job_id); fprintf(out, ",\n");
    fprintf(out, "  \"contract_version\": "); vjson_write_string(out, job->contract_version); fprintf(out, ",\n");
    fprintf(out, "  \"platform\": "); vjson_write_string(out, job->platform); fprintf(out, ",\n");
    fprintf(out, "  \"operation\": "); vjson_write_string(out, job->operation); fprintf(out, ",\n");
    fprintf(out, "  \"state\": "); vjson_write_string(out, v_job_state_name(job->state)); fprintf(out, ",\n");
    fprintf(out, "  \"cancel_requested\": %s,\n", job->cancel_requested ? "true" : "false");
    fprintf(out, "  \"timeout_seconds\": %u,\n", job->timeout_seconds);
    fprintf(out, "  \"created_at_utc\": "); vjson_write_string(out, job->created_at_utc); fprintf(out, ",\n");
    fprintf(out, "  \"started_at_utc\": "); vjson_write_string(out, job->started_at_utc[0] ? job->started_at_utc : NULL); fprintf(out, ",\n");
    fprintf(out, "  \"finished_at_utc\": "); vjson_write_string(out, job->finished_at_utc[0] ? job->finished_at_utc : NULL); fprintf(out, ",\n");

    fprintf(out, "  \"inputs\": [");
    for (size_t i = 0; i < job->inputs.count; ++i) {
        const v_artifact *a = &job->inputs.items[i];
        fprintf(out, "%s\n    {\"id\": ", i ? "," : "");
        vjson_write_string(out, a->id);
        fprintf(out, ", \"uri\": "); vjson_write_string(out, a->uri[0] ? a->uri : NULL);
        fprintf(out, ", \"local_path\": "); vjson_write_string(out, a->local_path);
        fprintf(out, ", \"size_bytes\": %llu", (unsigned long long)a->size_bytes);
        fprintf(out, ", \"sha256\": "); vjson_write_string(out, a->has_sha256 ? a->sha256 : NULL);
        fprintf(out, "}");
    }
    fprintf(out, "%s]\n", job->inputs.count ? "\n  " : "");

    fprintf(out, "  ,\"outputs\": [");
    for (size_t i = 0; i < job->outputs.count; ++i) {
        const v_artifact *a = &job->outputs.items[i];
        fprintf(out, "%s\n    {\"id\": ", i ? "," : "");
        vjson_write_string(out, a->id);
        fprintf(out, ", \"uri\": "); vjson_write_string(out, a->uri);
        fprintf(out, ", \"local_path\": "); vjson_write_string(out, a->local_path);
        fprintf(out, ", \"media_type\": "); vjson_write_string(out, a->media_type);
        fprintf(out, ", \"size_bytes\": %llu", (unsigned long long)a->size_bytes);
        fprintf(out, ", \"sha256\": "); vjson_write_string(out, a->has_sha256 ? a->sha256 : NULL);
        fprintf(out, "}");
    }
    fprintf(out, "%s]\n", job->outputs.count ? "\n  " : "");

    fprintf(out, "  ,\"progress\": [");
    for (size_t i = 0; i < job->progress_count; ++i) {
        const v_progress *p = &job->progress[i];
        fprintf(out, "%s\n    {\"state\": ", i ? "," : "");
        vjson_write_string(out, v_job_state_name(p->state));
        fprintf(out, ", \"percent\": %u, \"message\": ", p->percent);
        vjson_write_string(out, p->message);
        fprintf(out, ", \"ts_utc\": "); vjson_write_string(out, p->ts_utc);
        fprintf(out, "}");
    }
    fprintf(out, "%s]\n", job->progress_count ? "\n  " : "");

    fprintf(out, "  ,\"diagnostics\": [");
    for (size_t i = 0; i < job->diagnostics_count; ++i) {
        fprintf(out, "%s", i ? ", " : "");
        vjson_write_string(out, job->diagnostics[i]);
    }
    fprintf(out, "],\n");

    fprintf(out, "  \"error\": "); write_error(out, &job->error); fprintf(out, "\n");
    fprintf(out, "}\n");
}
