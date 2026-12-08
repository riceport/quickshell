import QtQml
import Quickshell
import Quickshell.Io
import Quickshell.Windows as QSWin

QtObject {
    id: root

    property bool active: false
    property string config: "login"
    property string configDirectory: "/etc/pam.d"
    property string user: ""
    readonly property string message: root._message
    readonly property bool messageIsError: root._messageIsError
    readonly property bool responseRequired: root._responseRequired
    readonly property bool responseVisible: false

    property string _message: ""
    property bool _messageIsError: false
    property bool _responseRequired: false
    property bool _verifying: false
    property int _failures: 0
    readonly property int _maxFailures: 3
    readonly property bool _biometric: /fprint|howdy|visage|face|u2f|yubi/i.test(root.config)

    signal completed(int result)
    signal error(int error)
    signal pamMessage()

    property Timer _unavailable: Timer {
        interval: 50
        onTriggered: root._finish(PamResult.Error)
    }

    property Timer _prompt: Timer {
        interval: 0
        onTriggered: {
            if (!root.active) return;
            root._message = "Password: ";
            root._messageIsError = false;
            root._responseRequired = true;
            root.pamMessage();
        }
    }

    property Connections _session: Connections {
        target: QSWin.Session
        function onUserVerified(verified, result) {
            if (!root._verifying) return;
            root._verifying = false;
            if (verified) {
                root._failures = 0;
                root._finish(PamResult.Success);
                return;
            }
            root._failures += 1;
            if (root._failures >= root._maxFailures) root._windowsLock.running = true;
            root._finish(PamResult.Failed);
        }
    }

    property Process _windowsLock: Process {
        command: ["riceport-session", "lock-and-wait"]
        onExited: (exitCode, exitStatus) => {
            if (exitCode !== 0) return;
            root._failures = 0;
            root.abort();
            root.completed(PamResult.Success);
        }
    }

    function _finish(result) {
        root._responseRequired = false;
        root.active = false;
        root.completed(result);
    }

    function start() {
        if (root.active || root._windowsLock.running) return false;
        root.active = true;
        root._message = "";
        root._messageIsError = false;
        if (root._biometric) root._unavailable.start();
        else root._prompt.start();
        return true;
    }

    function abort() {
        root._unavailable.stop();
        root._prompt.stop();
        root._verifying = false;
        root._responseRequired = false;
        root.active = false;
    }

    function respond(response) {
        if (!root._responseRequired) {
            console.warn("PamContext response was ignored as this context does not require one.");
            return;
        }
        root._responseRequired = false;
        root._verifying = true;
        QSWin.Session.verifyPassword(response);
    }
}
