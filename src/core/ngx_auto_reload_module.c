
/*
 * Copyright (C) Nginx, Inc.
 */


#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_auto_reload_module.h>


static void *ngx_auto_reload_create_conf(ngx_cycle_t *cycle);
static char *ngx_auto_reload_init_conf(ngx_cycle_t *cycle, void *conf);


static ngx_command_t  ngx_auto_reload_commands[] = {

    { ngx_string("auto_reload"),
      NGX_MAIN_CONF|NGX_DIRECT_CONF|NGX_CONF_FLAG,
      ngx_conf_set_flag_slot,
      0,
      offsetof(ngx_auto_reload_conf_t, enabled),
      NULL },

    { ngx_string("auto_reload_interval"),
      NGX_MAIN_CONF|NGX_DIRECT_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_msec_slot,
      0,
      offsetof(ngx_auto_reload_conf_t, interval),
      NULL },

      ngx_null_command
};


static ngx_core_module_t  ngx_auto_reload_module_ctx = {
    ngx_string("auto_reload"),
    ngx_auto_reload_create_conf,
    ngx_auto_reload_init_conf
};


ngx_module_t  ngx_auto_reload_module = {
    NGX_MODULE_V1,
    &ngx_auto_reload_module_ctx,           /* module context */
    ngx_auto_reload_commands,              /* module directives */
    NGX_CORE_MODULE,                       /* module type */
    NULL,                                  /* init master */
    NULL,                                  /* init module */
    NULL,                                  /* init process */
    NULL,                                  /* init thread */
    NULL,                                  /* exit thread */
    NULL,                                  /* exit process */
    NULL,                                  /* exit master */
    NGX_MODULE_V1_PADDING
};


static void *
ngx_auto_reload_create_conf(ngx_cycle_t *cycle)
{
    ngx_auto_reload_conf_t  *conf;

    conf = ngx_pcalloc(cycle->pool, sizeof(ngx_auto_reload_conf_t));
    if (conf == NULL) {
        return NULL;
    }

    conf->enabled = NGX_CONF_UNSET;
    conf->interval = NGX_CONF_UNSET_MSEC;

    /*
     * Pre-allocate the watched_files array so that ngx_auto_reload_add_file()
     * can safely push into it as soon as other modules' configurations are
     * being parsed (i.e. before init_conf runs).
     */
    if (ngx_array_init(&conf->watched_files, cycle->pool, 8,
                       sizeof(ngx_auto_reload_file_t))
        != NGX_OK)
    {
        return NULL;
    }

    return conf;
}


static char *
ngx_auto_reload_init_conf(ngx_cycle_t *cycle, void *data)
{
    ngx_auto_reload_conf_t  *conf = data;
    ngx_uint_t               i;
    ngx_conf_dump_t         *cd;
    ngx_str_t                path;
    ngx_file_info_t          fi;

    ngx_conf_init_value(conf->enabled, 0);
    ngx_conf_init_msec_value(conf->interval, 5000);

    if (!conf->enabled) {
        return NGX_CONF_OK;
    }

    /* Add all parsed configuration files (main + includes) to the watch list */

    cd = cycle->config_dump.elts;

    for (i = 0; i < cycle->config_dump.nelts; i++) {

        if (cd[i].name.len == 0) {
            continue;
        }

        if (ngx_file_info(cd[i].name.data, &fi) == NGX_FILE_ERROR) {
            ngx_log_error(NGX_LOG_WARN, cycle->log, ngx_errno,
                          "auto_reload: " ngx_file_info_n
                          " \"%s\" failed, skipping", cd[i].name.data);
            continue;
        }

        path = cd[i].name;

        if (ngx_auto_reload_add_file(cycle, &path) != NGX_OK) {
            return NGX_CONF_ERROR;
        }
    }

    /*
     * Also ensure the main configuration file itself is watched even if
     * NGX_DEBUG / config dump is not enabled (config_dump may be empty
     * when dump is skipped).
     */
    if (cycle->conf_file.len > 0) {
        if (ngx_auto_reload_add_file(cycle, &cycle->conf_file) != NGX_OK) {
            return NGX_CONF_ERROR;
        }
    }

    return NGX_CONF_OK;
}


/*
 * ngx_auto_reload_add_file() - register a file for hot-reload watching.
 *
 * Called by this module's init_conf (for config files) and by SSL modules'
 * merge/init hooks (for certificate / truststore files).  Duplicate paths
 * are silently ignored.  The caller does not need to check whether
 * auto_reload is enabled; the check function does that at run time.
 */
ngx_int_t
ngx_auto_reload_add_file(ngx_cycle_t *cycle, ngx_str_t *path)
{
    ngx_uint_t               i;
    ngx_auto_reload_conf_t  *conf;
    ngx_auto_reload_file_t  *wf;
    ngx_file_info_t          fi;
    u_char                  *p;

    if (path == NULL || path->len == 0 || path->data == NULL) {
        return NGX_OK;
    }

    conf = (ngx_auto_reload_conf_t *)
               ngx_get_conf(cycle->conf_ctx, ngx_auto_reload_module);

    if (conf == NULL) {
        return NGX_OK;
    }

    /* Skip duplicates to avoid redundant stat() calls */
    wf = conf->watched_files.elts;
    for (i = 0; i < conf->watched_files.nelts; i++) {
        if (wf[i].path.len == path->len
            && ngx_strncmp(wf[i].path.data, path->data, path->len) == 0)
        {
            return NGX_OK;
        }
    }

    wf = ngx_array_push(&conf->watched_files);
    if (wf == NULL) {
        return NGX_ERROR;
    }

    p = ngx_pnalloc(cycle->pool, path->len + 1);
    if (p == NULL) {
        return NGX_ERROR;
    }

    ngx_cpystrn(p, path->data, path->len + 1);

    wf->path.data = p;
    wf->path.len  = path->len;

    if (ngx_file_info(path->data, &fi) == NGX_FILE_ERROR) {
        /*
         * File may not exist yet (e.g. future cert).  Use mtime 0 so that
         * once it appears (or is written) a change is detected on next poll.
         */
        wf->mtime = 0;
    } else {
        wf->mtime = ngx_file_mtime(&fi);
    }

    ngx_log_debug1(NGX_LOG_DEBUG_CORE, cycle->log, 0,
                   "auto_reload: watching \"%s\"", wf->path.data);

    return NGX_OK;
}


/*
 * ngx_auto_reload_check() - poll watched files for modifications.
 *
 * Called by the master process after each sigsuspend() wake-up.
 * Triggers a reconfigure (SIGHUP equivalent) when any watched file has
 * been modified since the last snapshot.
 */
void
ngx_auto_reload_check(ngx_cycle_t *cycle)
{
    ngx_uint_t               i;
    ngx_auto_reload_conf_t  *conf;
    ngx_auto_reload_file_t  *wf;
    ngx_file_info_t          fi;
    time_t                   mtime;
    static time_t            last_check;

    conf = (ngx_auto_reload_conf_t *)
               ngx_get_conf(cycle->conf_ctx, ngx_auto_reload_module);

    if (conf == NULL || !conf->enabled) {
        return;
    }

    /* Rate-limit checks to the configured interval */
    if (ngx_time() - last_check < (time_t) (conf->interval / 1000)) {
        return;
    }

    last_check = ngx_time();

    wf = conf->watched_files.elts;

    for (i = 0; i < conf->watched_files.nelts; i++) {

        if (ngx_file_info(wf[i].path.data, &fi) == NGX_FILE_ERROR) {
            continue;
        }

        mtime = ngx_file_mtime(&fi);

        if (mtime != wf[i].mtime) {
            ngx_log_error(NGX_LOG_NOTICE, cycle->log, 0,
                          "auto_reload: file \"%s\" changed, reconfiguring",
                          wf[i].path.data);
            ngx_reconfigure = 1;
            return;
        }
    }
}
