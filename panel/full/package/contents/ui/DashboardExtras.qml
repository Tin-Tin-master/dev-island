import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as C
import QtQuick.Dialogs

C.ScrollView {
    id: extras
    clip: true
    contentWidth: availableWidth
    property var newRequest: () => new XMLHttpRequest()
    property var pending: null
    property int generation: 0
    property var cities: []
    property var forecast: []
    property string location: ""
    property string status: ""
    property color selectedColour: "#4285a4"

    function cancel() {
        ++generation
        deadline.stop()
        const previous = pending
        pending = null
        if (previous) previous.abort()
    }
    function clearWeather() {
        cancel()
        cities = []
        forecast = []
        location = ""
        status = ""
    }
    function fetch(url, accept) {
        cancel()
        const token = generation
        const xhr = newRequest()
        pending = xhr
        status = qsTr("Loading…")
        xhr.onreadystatechange = function() {
            if (token !== generation || xhr.readyState !== 4) return
            deadline.stop()
            pending = null
            if (xhr.status !== 200) {
                status = qsTr("Weather service unavailable. Try again.")
                return
            }
            try {
                if (xhr.responseText.length > 65536) throw Error("response")
                accept(JSON.parse(xhr.responseText))
            } catch (_) {
                status = qsTr("The weather service returned an unreadable response.")
            }
        }
        try {
            xhr.open("GET", url)
            deadline.start()
            xhr.send()
        } catch (_) {
            cancel()
            status = qsTr("Weather service unavailable. Try again.")
        }
    }
    function searchCity(name) {
        clearWeather()
        name = name.trim()
        if (name.length < 2) { status = qsTr("Enter at least two letters."); return }
        fetch("https://geocoding-api.open-meteo.com/v1/search?count=6&language="
              + encodeURIComponent(Qt.locale().name.split("_")[0]) + "&name=" + encodeURIComponent(name), data => {
            if (!data || (data.results !== undefined && !Array.isArray(data.results))) throw Error("locations")
            const results = (data.results || []).filter(c => c && typeof c.name === "string"
                && Number.isFinite(c.latitude) && Math.abs(c.latitude) <= 90
                && Number.isFinite(c.longitude) && Math.abs(c.longitude) <= 180)
            cities = results.slice(0, 6).map(c => ({
                name: [c.name, c.admin1 === c.name ? "" : c.admin1, c.country].filter(Boolean).join(", "),
                latitude: c.latitude, longitude: c.longitude
            }))
            cityList.currentIndex = cities.length ? 0 : -1
            status = cities.length ? "" : qsTr("No matching city.")
        })
    }
    function showForecast(index) {
        if (index < 0 || index >= cities.length) return
        const city = cities[index]
        location = city.name
        forecast = []
        fetch("https://api.open-meteo.com/v1/forecast?timezone=auto&forecast_days=3"
              + "&daily=temperature_2m_min,temperature_2m_max,weather_code&latitude=" + city.latitude
              + "&longitude=" + city.longitude, data => {
            const d = data.daily
            if (!d || ![d.time, d.temperature_2m_min, d.temperature_2m_max, d.weather_code]
                    .every(a => Array.isArray(a) && a.length === 3)) throw Error("days")
            const days = d.time.map((date, i) => {
                if (typeof date !== "string" || !/^\d{4}-\d{2}-\d{2}$/.test(date)
                        || !Number.isFinite(d.temperature_2m_min[i]) || !Number.isFinite(d.temperature_2m_max[i]))
                    throw Error("temperatures")
                return {date: date, low: Math.round(d.temperature_2m_min[i]), high: Math.round(d.temperature_2m_max[i]),
                    condition: weatherLabel(d.weather_code[i])}
            })
            forecast = days
            status = ""
        })
    }
    function weatherLabel(code) {
        if (code === 0) return qsTr("Clear")
        if ([1, 2].includes(code)) return qsTr("Partly cloudy")
        if (code === 3) return qsTr("Overcast")
        if ([45, 48].includes(code)) return qsTr("Fog")
        if ([51, 53, 55, 56, 57].includes(code)) return qsTr("Drizzle")
        if ([61, 63, 65, 66, 67, 80, 81, 82].includes(code)) return qsTr("Rain")
        if ([71, 73, 75, 77, 85, 86].includes(code)) return qsTr("Snow")
        if ([95, 96, 99].includes(code)) return qsTr("Thunderstorm")
        return ""
    }
    Component.onDestruction: cancel()
    onVisibleChanged: if (!visible && pending) {cancel(); status = ""}
    Timer {
        id: deadline
        interval: 10000
        onTriggered: { extras.cancel(); extras.status = qsTr("Weather service timed out. Try again.") }
    }
    ColorDialog {
        id: chooser
        objectName: "dashboardColourDialog"
        title: qsTr("Choose a colour")
        onAccepted: extras.selectedColour = selectedColor
    }
    ColumnLayout {
        width: extras.availableWidth
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            C.TextField {
                id: query
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                maximumLength: 120
                placeholderText: qsTr("City name")
                Accessible.name: placeholderText
                onTextEdited: extras.clearWeather()
                onAccepted: extras.searchCity(text)
            }
            C.Button { text: qsTr("Find"); enabled: query.text.trim().length >= 2; onClicked: extras.searchCity(query.text) }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: extras.cities.length > 0
            C.ComboBox {
                id: cityList
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                textRole: "name"
                model: extras.cities
                Accessible.name: qsTr("Matching cities")
                onActivated: {extras.cancel(); extras.status = ""; extras.location = ""; extras.forecast = []}
            }
            C.Button { text: qsTr("Forecast"); onClicked: extras.showForecast(cityList.currentIndex) }
        }
        C.Label { text: extras.status || extras.location; visible: !!text; textFormat: Text.PlainText; wrapMode: Text.Wrap; Layout.fillWidth: true }
        Repeater {
            model: extras.forecast
            C.Label {
                required property var modelData
                text: qsTr("%1   %2° / %3°C   %4").arg(modelData.date).arg(modelData.low).arg(modelData.high).arg(modelData.condition)
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }
        C.Label {
            text: '<a href="https://open-meteo.com/">Open-Meteo</a> · <a href="https://www.geonames.org/">GeoNames</a>'
            onLinkActivated: link => Qt.openUrlExternally(link)
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.fillWidth: true
            C.Button { objectName: "dashboardColourButton"; text: qsTr("Choose colour…"); onClicked: {chooser.selectedColor = extras.selectedColour; chooser.open()} }
            Rectangle { width: 20; height: 20; color: extras.selectedColour; border.color: extras.palette.mid; radius: 3 }
            C.TextField {
                text: extras.selectedColour.toString().toUpperCase()
                Accessible.name: qsTr("Selected colour in hexadecimal")
                readOnly: true
                selectByMouse: true
                Layout.fillWidth: true
                Layout.minimumWidth: 0
            }
        }
    }
}
