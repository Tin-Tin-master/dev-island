import QtQuick
import QtTest
import "../../panel/full/package/contents/ui" as Island

TestCase {
    id: scene
    name: "DashboardExtras"
    width: 360; height: 300
    visible: true
    when: windowShown
    property var calls: []
    function fakeRequest() {
        const call = {
            url: "", readyState: 0, status: 0, responseText: "", aborted: false,
            onreadystatechange: null,
            open: function(method, url) { this.url = url },
            send: function() {},
            abort: function() { this.aborted = true },
            deliver: function(status, body) {
                this.status = status; this.responseText = body; this.readyState = 4
                this.onreadystatechange()
            }
        }
        calls = calls.concat([call])
        return call
    }
    Component {
        id: page
        Island.DashboardExtras { anchors.fill: parent; newRequest: scene.fakeRequest }
    }
    function init() { calls = [] }
    function test_colourSelectionRequiresNoNetwork() {
        const extras = createTemporaryObject(page, scene)
        const chooser = findChild(extras, "dashboardColourDialog")
        const button = findChild(extras, "dashboardColourButton")
        tryVerify(() => button.width > 1 && button.height > 1)
        mouseClick(button)
        tryCompare(chooser, "visible", true)
        chooser.selectedColor = "#25814d"
        chooser.accept()
        compare(extras.selectedColour.toString(), "#25814d")
        compare(calls.length, 0)
    }
    function test_onlyExplicitRequestsAndChosenCityReceivesThreeDays() {
        const extras = createTemporaryObject(page, scene)
        verify(extras)
        compare(calls.length, 0)
        extras.searchCity("X")
        compare(calls.length, 0)
        extras.searchCity("Abc & Def")
        compare(calls.length, 1)
        verify(calls[0].url.includes("Abc%20%26%20Def"))
        calls[0].deliver(200, JSON.stringify({results: [
            {name:"Springfield", country:"US", latitude:39.8, longitude:-89.65},
            {name:"Springfield", country:"NZ", latitude:-43.3, longitude:171.9},
            {name:"Bad coordinates", latitude:103, longitude:3}
        ]}))
        compare(extras.cities.length, 2)
        compare(calls.length, 1)
        extras.showForecast(1)
        verify(calls[1].url.includes("latitude=-43.3&longitude=171.9"))
        calls[1].deliver(200, JSON.stringify({daily:{
            time:["2026-12-13","2026-12-14","2026-12-15"],
            temperature_2m_min:[-2.1,0,4], temperature_2m_max:[4.7,8,9], weather_code:[71,2,61]}}))
        compare(extras.forecast.length, 3)
        compare(extras.forecast[0].low, -2)
        compare(extras.forecast[0].high, 5)
        compare(extras.forecast[0].condition, "Snow")
        compare(extras.location, "Springfield, NZ")
        compare(calls.length, 2)
    }
    function test_staleSearchCloseAndOutage() {
        const extras = createTemporaryObject(page, scene)
        extras.searchCity("First")
        extras.searchCity("Second")
        verify(calls[0].aborted)
        calls[0].deliver(200, JSON.stringify({results:[{name:"Stale", latitude:0, longitude:0}]}))
        compare(extras.cities.length, 0)
        calls[1].deliver(503, "")
        verify(extras.status.includes("unavailable"))
        extras.searchCity("No result")
        calls[2].deliver(200, "{}")
        verify(extras.status.includes("No matching"))
        extras.searchCity("Invalid")
        calls[3].deliver(200, "{")
        verify(extras.status.includes("unreadable"))
        extras.searchCity("Leaving")
        extras.visible = false
        verify(calls[4].aborted)
        calls[4].deliver(200, '{"results":[{"name":"Late","latitude":1,"longitude":1}]}')
        compare(extras.cities.length, 0)
    }
}
