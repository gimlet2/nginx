
/*
 * Copyright (C) Nginx, Inc.
 */


#ifndef _NGX_AUTO_RELOAD_MODULE_H_INCLUDED_
#define _NGX_AUTO_RELOAD_MODULE_H_INCLUDED_


#include <ngx_config.h>
#include <ngx_core.h>


typedef struct {
    ngx_str_t            path;
    time_t               mtime;
} ngx_auto_reload_file_t;


typedef struct {
    ngx_flag_t           enabled;
    ngx_msec_t           interval;
    ngx_array_t          watched_files;  /* ngx_auto_reload_file_t */
} ngx_auto_reload_conf_t;


ngx_int_t ngx_auto_reload_add_file(ngx_cycle_t *cycle, ngx_str_t *path);
void ngx_auto_reload_check(ngx_cycle_t *cycle);


extern ngx_module_t  ngx_auto_reload_module;


#endif /* _NGX_AUTO_RELOAD_MODULE_H_INCLUDED_ */
