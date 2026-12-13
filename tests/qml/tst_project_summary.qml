import QtQuick
import QtTest
import "../../panel/full/package/contents/ui" as Island

TestCase {
    id: scene
    name: "ProjectStatus"
    width: 330; height: 180
    visible: true
    when: windowShown
    QtObject {
        id: store
        property int requests: 0
        property string folder: ""
        signal gitSummary(string path, string result)
        function inspectGit(path) { folder = path; ++requests }
    }
    Island.ProjectActions {
        id: actions
        width: scene.width
        entry: ({id:"q", label:"Fixture", kind:"project", target:"/fixture", project:{}})
        utilities: store
    }
    SignalSpy { id: launches; target: actions; signalName: "requested" }
    function test_statusDoesNotLaunchOrCloseProjectActions() {
        compare(store.requests, 0)
        const button = findChild(actions, "project-q-git-status")
        mouseClick(button)
        compare(store.folder, "/fixture")
        compare(store.requests, 1)
        verify(!button.enabled)
        store.gitSummary("/another-project", "Other")
        verify(!button.enabled)
        store.gitSummary("/fixture", "main · 1 staged · 0 modified · 2 untracked")
        compare(actions.summary, "main · 1 staged · 0 modified · 2 untracked")
        verify(button.enabled)
        compare(launches.count, 0)
        mouseClick(findChild(actions, "project-q-folder"))
        compare(launches.count, 1)
        compare(launches.signalArguments[0][0], "folder")
    }
}
