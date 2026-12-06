import QtQuick
import org.kde.taskmanager 0.1 as TaskManager

Item {
    id: root

    property var screenGeometry: null
    property bool activeScreenOnly: true

    property bool maximizedExists: false
    property bool visibleExists: false

    TaskManager.VirtualDesktopInfo {
        id: virtualDesktopInfo
    }

    TaskManager.ActivityInfo {
        id: activityInfo
    }

    TaskManager.TasksModel {
        id: tasksModel
        sortMode: TaskManager.TasksModel.SortVirtualDesktop
        groupMode: TaskManager.TasksModel.GroupDisabled
        virtualDesktop: virtualDesktopInfo.currentDesktop
        activity: activityInfo.currentActivity
        screenGeometry: root.screenGeometry
        filterByVirtualDesktop: true
        filterByScreen: root.activeScreenOnly && root.screenGeometry !== null && root.screenGeometry !== undefined
        filterByActivity: true
        filterMinimized: true

        onDataChanged: Qt.callLater(root.refresh)
        onCountChanged: Qt.callLater(root.refresh)
        onModelReset: Qt.callLater(root.refresh)
    }

    function refresh() {
        let anyVisible = false;
        let anyMax = false;
        const ATM = TaskManager.AbstractTasksModel;
        for (let i = 0; i < tasksModel.count; ++i) {
            const idx = tasksModel.index(i, 0);
            if (!tasksModel.data(idx, ATM.IsWindow)) {
                continue;
            }
            if (tasksModel.data(idx, ATM.IsMinimized)) {
                continue;
            }
            anyVisible = true;
            if (tasksModel.data(idx, ATM.IsMaximized) || tasksModel.data(idx, ATM.IsFullScreen)) {
                anyMax = true;
                break;
            }
        }
        visibleExists = anyVisible;
        maximizedExists = anyMax;
    }

    Component.onCompleted: Qt.callLater(refresh)
}
