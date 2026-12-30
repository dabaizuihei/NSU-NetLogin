#include "core.h"

#import <Foundation/Foundation.h>

int nsu_https_download_file(const char *url, const char *dest_path, unsigned timeout_sec, volatile int *cancel_flag, char *final_url, size_t final_url_cap) {
    if (final_url && final_url_cap) final_url[0] = 0;
    nsu_set_error("");
    if (!url || strncmp(url, "https://", 8) != 0 || !dest_path) {
        nsu_set_error("非法的下载地址");
        return 0;
    }
    if (timeout_sec == 0 || timeout_sec > 600) timeout_sec = 60;
    if (cancel_flag && *cancel_flag) {
        nsu_set_error("下载已取消");
        return 0;
    }

    NSString *ns_url = [NSString stringWithUTF8String:url];
    NSString *ns_dest = [NSString stringWithUTF8String:dest_path];
    NSURL *u = [NSURL URLWithString:ns_url];
    if (!u) {
        nsu_set_error("下载地址格式无效");
        return 0;
    }

    NSURLSessionConfiguration *cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
    cfg.timeoutIntervalForRequest = (NSTimeInterval)timeout_sec;
    cfg.timeoutIntervalForResource = (NSTimeInterval)(timeout_sec + 30);
    cfg.HTTPAdditionalHeaders = @{
        @"User-Agent": [NSString stringWithFormat:@"NSU-NetLogin/%s", NSU_VERSION]
    };
    NSURLSession *session = [NSURLSession sessionWithConfiguration:cfg];

    __block NSInteger status_code = 0;
    __block BOOL moved = NO;
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);

    NSURLSessionDownloadTask *task = [session downloadTaskWithURL:u
                                               completionHandler:^(NSURL *location, NSURLResponse *response, NSError *error) {
        if (!error && [response isKindOfClass:[NSHTTPURLResponse class]]) {
            status_code = ((NSHTTPURLResponse *)response).statusCode;
        }
        if (final_url && final_url_cap && response.URL) {
            snprintf(final_url, final_url_cap, "%s", response.URL.absoluteString.UTF8String);
        }
        if (!error && status_code == 200 && location) {
            NSFileManager *fm = [NSFileManager defaultManager];
            [fm removeItemAtPath:ns_dest error:nil];
            NSError *mv_err = nil;
            if ([fm moveItemAtPath:location.path toPath:ns_dest error:&mv_err]) {
                moved = YES;
            }
        }
        dispatch_semaphore_signal(sem);
    }];
    [task resume];

    uint64_t deadline_ms = nsu_tick_ms() + (uint64_t)(timeout_sec + 20) * 1000u;
    int completed = 0;
    while (1) {
        if (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(200 * NSEC_PER_MSEC))) == 0) {
            completed = 1;
            break;
        }
        int cancelled = (cancel_flag && *cancel_flag) != 0;
        int timed_out = nsu_tick_ms() >= deadline_ms;
        if (cancelled || timed_out) {
            [task cancel];
            (void)dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(5 * NSEC_PER_SEC)));
            if (cancelled) nsu_set_error("下载已取消");
            else nsu_set_error("下载超时");
            [session invalidateAndCancel];
            return 0;
        }
    }

    [session finishTasksAndInvalidate];
    if (!completed || !moved || status_code != 200) {
        nsu_set_error("HTTPS 下载失败（HTTP %ld），请检查网络连接", (long)status_code);
        return 0;
    }
    return 1;
}
