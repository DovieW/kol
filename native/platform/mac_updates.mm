#include "mac_updates.h"
#import <AppKit/AppKit.h>
#include <QCoreApplication>
#include <QDir>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#import <Sparkle/Sparkle.h>
#include <memory>

namespace {
QString bundlePath() {
    return QString::fromNSString(NSBundle.mainBundle.bundlePath);
}
bool successful(QProcess& process, const QString& program, const QStringList& args) {
    process.start(program, args);
    return process.waitForFinished(120000) && process.exitStatus() == QProcess::NormalExit &&
           process.exitCode() == 0;
}
QString verifiedSeal(const QString& bundle) {
    const QFileInfo info(bundle);
    QProcess process;
    if (!info.isDir() || info.isSymLink() ||
        !successful(process, "/usr/bin/codesign", {"--verify", "--deep", "--strict", bundle}) ||
        !successful(process, "/usr/bin/codesign", {"-dv", "--verbose=4", bundle}))
        return {};
    static const QRegularExpression seal(R"((?:^|\n)CDHash=([0-9a-fA-F]{40})(?:\n|$))");
    return seal.match(QString::fromUtf8(process.readAllStandardError())).captured(1);
}
bool copyVerified(const QString& path, const QString& destination, const QString& seal) {
    QProcess process;
    return !seal.isEmpty() && !QFileInfo::exists(destination) &&
           successful(process, "/usr/bin/ditto", {path, destination}) &&
           verifiedSeal(destination) == seal;
}
bool saveRestorePoint(const QString& root, const QString& bundle) {
    const QString dir = root + "/Restore";
    if (!QDir().mkpath(dir))
        return false;
    const auto seal = verifiedSeal(bundle);
    if (seal.isEmpty())
        return false;
    QSettings file(root + "/updates.ini", QSettings::IniFormat);
    const auto previous = file.value("seal").toString() + ".app";
    const auto candidate = seal + ".app";
    QDir store(dir);
    // Never replace the last working backup during an interrupted download.
    // A later launch of the new version promotes this verified candidate.
    static const QRegularExpression name(R"(^[0-9a-fA-F]{40}\.app$)");
    for (const auto& old : store.entryInfoList(QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot)) {
        if (old.fileName() != previous && old.fileName() != candidate &&
            name.match(old.fileName()).hasMatch())
            QDir(old.absoluteFilePath()).removeRecursively();
    }
    const auto target = store.filePath(candidate);
    if (verifiedSeal(target) != seal) {
        if (QFileInfo::exists(target)) {
            if (QFileInfo(target).isSymLink() || candidate == previous ||
                !QDir(target).removeRecursively())
                return false;
        }
        QTemporaryDir temp(dir + "/prepare-XXXXXX");
        if (!temp.isValid() || !copyVerified(bundle, temp.filePath("Kol.app"), seal) ||
            !store.rename(temp.filePath("Kol.app"), target))
            return false;
    }
    file.setValue("candidateVersion", KOL_VERSION);
    file.setValue("candidateRevision", KOL_REVISION);
    file.setValue("candidateSeal", seal);
    file.sync();
    return file.status() == QSettings::NoError;
}
} // namespace

namespace kol {
bool macUpdatesAvailable() {
    const QString path = bundlePath();
    return path.endsWith(".app") && !path.startsWith("/Volumes/") &&
           QFileInfo(path + "/Contents/Frameworks/Sparkle.framework/Sparkle").isExecutable() &&
           QFileInfo(path + "/Contents/Resources/rollback.sh").isFile();
}
void startMacRollback(const QString& root, QObject* parent, std::function<bool()> idle,
                      std::function<void(bool)> completed) {
    const auto bundle = bundlePath();
    const auto seal = QSettings(root + "/updates.ini", QSettings::IniFormat).value("seal").toString();
    static const QRegularExpression hash(R"(^[0-9a-fA-F]{40}$)");
    if (!macUpdatesAvailable() || !hash.match(seal).hasMatch())
        return completed(false);
    using Stage = std::shared_ptr<QTemporaryDir>;
    QtConcurrent::run([root, bundle, seal]() -> Stage {
        const auto previous = root + "/Restore/" + seal + ".app";
        auto temp =
            std::make_shared<QTemporaryDir>(QFileInfo(bundle).absolutePath() + "/.Kol-restore-XXXXXX");
        if (!temp->isValid() || verifiedSeal(previous) != seal ||
            !copyVerified(previous, temp->filePath("Kol.app"), seal) ||
            !QFile::copy(bundle + "/Contents/Resources/rollback.sh", temp->filePath("rollback.sh")))
            return {};
        return temp;
    }).then(parent, [idle, completed, bundle, seal](Stage temp) {
        if (!temp || !idle() ||
            !QProcess::startDetached("/bin/bash",
                                     {temp->filePath("rollback.sh"), bundle,
                                      QString::number(QCoreApplication::applicationPid()), seal}))
            return completed(false);
        temp->setAutoRemove(false);
        completed(true);
    });
}
} // namespace kol

// Sparkle handles signed-feed and archive verification, extraction and installation.
// Only the resident app loads the framework. Its CLI and tests can run outside a bundle.
@interface KolUpdateDriver : NSObject <SPUUserDriver, SPUUpdaterDelegate> {
  @public
    QPointer<QObject> owner;
    QString root;
    QString result;
    bool preview;
    std::function<bool()> idle;
    std::function<void(QString, QString)> completed;
}
@property(nonatomic, strong) SPUUpdater* updater;
@end

@implementation KolUpdateDriver
- (void)showUpdatePermissionRequest:(SPUUpdatePermissionRequest*)request
                              reply:(void (^)(SUUpdatePermissionResponse*))reply {
    reply([[NSClassFromString(@"SUUpdatePermissionResponse") alloc] initWithAutomaticUpdateChecks:NO
                                                                                sendSystemProfile:NO]);
}
- (NSSet<NSString*>*)allowedChannelsForUpdater:(SPUUpdater*)updater {
    return preview ? [NSSet setWithObject:@"preview"] : [NSSet set];
}
- (void)showUpdateFoundWithAppcastItem:(SUAppcastItem*)item
                                 state:(SPUUserUpdateState*)state
                                 reply:(void (^)(SPUUserUpdateChoice))reply {
    if (!owner || !idle() || item.informationOnlyUpdate) {
        result = "deferred";
        reply(SPUUserUpdateChoiceDismiss);
        return;
    }
    reply(SPUUserUpdateChoiceInstall);
}
- (void)showReadyToInstallAndRelaunch:(void (^)(SPUUserUpdateChoice))reply {
    if (!owner || !idle()) {
        result = "deferred";
        // At this stage Skip cancels only this attempt. Dismiss can still install on quit.
        reply(SPUUserUpdateChoiceSkip);
        return;
    }
    // Copy and verify off the event loop. A new recording can still start.
    QtConcurrent::run(saveRestorePoint, root, bundlePath()).then(owner.data(), [self, reply](bool saved) {
        if (!saved || !self->owner || !self->idle()) {
            self->result = saved ? "deferred" : "backupFailed";
            reply(SPUUserUpdateChoiceSkip);
        } else {
            self->result = "installing";
            reply(SPUUserUpdateChoiceInstall);
        }
    });
}
- (BOOL)updater:(SPUUpdater*)updater
    shouldPostponeRelaunchForUpdate:(SUAppcastItem*)item
                 untilInvokingBlock:(void (^)(void))proceed {
    if (!owner || idle())
        return NO;
    auto* timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [self, timer, proceed] {
        if (self->idle()) {
            timer->stop();
            timer->deleteLater();
            proceed();
        }
    });
    timer->start(3000);
    return YES;
}
- (void)showUpdateNotFoundWithError:(NSError*)error acknowledgement:(void (^)(void))acknowledge {
    result = "current";
    acknowledge();
}
- (void)showUpdaterError:(NSError*)error acknowledgement:(void (^)(void))acknowledge {
    if (result != "deferred")
        result = "failed";
    acknowledge();
}
- (void)updater:(SPUUpdater*)updater
    didFinishUpdateCycleForUpdateCheck:(SPUUpdateCheck)check
                                 error:(NSError*)error {
    if (!owner || !completed)
        return;
    auto callback = std::move(completed);
    if (result == "backupFailed")
        callback("failed", "Could not create a verified restore point. Check free space and retry.");
    else if (result == "failed" || result.isEmpty() || (result == "installing" && error))
        callback("failed", "The signed Mac update did not complete. Check your connection and retry.");
    else
        callback(result, {});
}
- (void)showUpdateInstalledAndRelaunched:(BOOL)relaunched acknowledgement:(void (^)(void))acknowledge {
    acknowledge();
}
- (void)showUserInitiatedUpdateCheckWithCancellation:(void (^)(void))cancel {
}
- (void)showUpdateReleaseNotesWithDownloadData:(SPUDownloadData*)data {
}
- (void)showUpdateReleaseNotesFailedToDownloadWithError:(NSError*)error {
}
- (void)showDownloadInitiatedWithCancellation:(void (^)(void))cancel {
}
- (void)showDownloadDidReceiveExpectedContentLength:(uint64_t)length {
}
- (void)showDownloadDidReceiveDataOfLength:(uint64_t)length {
}
- (void)showDownloadDidStartExtractingUpdate {
}
- (void)showExtractionReceivedProgress:(double)progress {
}
- (void)showInstallingUpdateWithApplicationTerminated:(BOOL)terminated
                          retryTerminatingApplication:(void (^)(void))retry {
}
- (void)dismissUpdateInstallation {
}
@end

namespace kol {
void checkMacUpdate(const QString& root, const QString& channel, QObject* parent,
                    std::function<bool()> idle, std::function<void(QString, QString)> completed) {
    static KolUpdateDriver* driver = [KolUpdateDriver new];
    if (!driver.updater) {
        NSBundle* app = NSBundle.mainBundle;
        NSBundle* framework =
            [NSBundle bundleWithPath:[app.privateFrameworksPath
                                         stringByAppendingPathComponent:@"Sparkle.framework"]];
        NSError* error = nil;
        if ([framework loadAndReturnError:&error])
            driver.updater = [[NSClassFromString(@"SPUUpdater") alloc] initWithHostBundle:app
                                                                        applicationBundle:app
                                                                               userDriver:driver
                                                                                 delegate:driver];
        if (![driver.updater startUpdater:&error]) {
            driver.updater = nil;
            completed("failed", "Cannot start Sparkle. Reinstall the packaged Mac app.");
            return;
        }
    }
    driver->owner = parent;
    driver->root = root;
    driver->preview = channel == "preview";
    driver->result.clear();
    driver->idle = std::move(idle);
    driver->completed = std::move(completed);
    [driver.updater checkForUpdates];
}
} // namespace kol
