/* Patched copy of stock /html/index.html: adds Time+Dash (mode 4). */
static const char INDEX_PATCHED[] PROGMEM = R"HTML(<!DOCTYPE html>
<html>
<head>
<title>Smart Weather clock</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<link rel="icon" href="data:,">
<link rel="stylesheet" type="text/css" href="style.css">
</head>
<body>
<h1 style="text-align: center;color: #747b7f;">Nixie</h1>
<div class="WiFi-settings">
<p class=p_style>
 Display content selection:
	<select  style="width: 35%; float: right;" id="display" name="option" onchange="sendvalue(document.getElementById('display'),this.value)">
	    <option value="0">time</option>
	    <option value="1">temperature and humidity</option>
	    <option value="2">date</option>
	    <option value="4">Time+Dash</option>
	</select>
</p>
<p class=p_style>Theme selection:
	<select style="width: 35%; float: right;"  id="themeselect" name="option" onchange="sendvalue(document.getElementById('themeselect'),this.value)">
		<script>
		const themes = ['theme1','theme2','theme3','theme4','theme5','theme6','theme7','theme8','theme9','custom'];
		themes.forEach((themes, i) => {
		document.write(`<option value="${i}">${themes}</option>`);
		});
		</script>
	</select>
</p>
<p class=p_style>Animation selection: 
	<select style="width: 35%; float: right;"  id="giflist" name="option" onchange="sendvalue(document.getElementById('giflist'),this.value)">
		<option value="0">gif0</option>
		<option value="1">gif1</option>
		<option value="2">gif2</option>
		<option value="3">gif3</option>
		<option value="4">gif4</option>
		<option value="5">custom</option>
</select></p>
</div>
<h2 style="text-align: center;color: #747b7f;">Time setting</h2>
<div class="WiFi-settings">
 <p class=p_style>Y:&nbsp;&nbsp;
	<select style="width: 35%;" id="year" name="year" onchange="sendvalue(document.getElementById('year'), this.value)">
     <script>
		for(let i=2000; i<=2099; i++) {
			document.write(`<option value="${i-2000}">${i}</option>`);
		}
	</script>
</select>
&nbsp;&nbsp;M:&nbsp;&nbsp;<select style="width: 35%;" id="month" name="month" onchange="sendvalue(document.getElementById('month'), this.value)">
		<script>
		const months = ['January','February','March','April','May','June','July','August','September','October','November','December'];
		months.forEach((month, i) => {
		document.write(`<option value="${i+1}">${month}</option>`);
		});
		</script>
</select>
&nbsp;&nbsp;D:&nbsp;&nbsp;<select style="width: 35%;" id="day" name="day" onchange="sendvalue(document.getElementById('day'), this.value)">
    <script>
		for(let i=1; i<=31; i++) {
			document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
		}
	</script>
</select>
</p>
 <p class=p_style>
		H:&nbsp;&nbsp;
        <select style="width: 35%;" id="Hour" name="Hour" onchange="sendvalue(document.getElementById('Hour'), this.value)">
             <script>
                                for(let i=0; i<24; i++) {
                                    document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
                                }
                            </script>
        </select>
		&nbsp;&nbsp;M:&nbsp;&nbsp;
        <select style="width: 35%;" id="minute" name="minute" onchange="sendvalue(document.getElementById('minute'), this.value)">
            <script>
				for(let i=0; i<60; i++) {
					document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
				}
			</script>
        </select>
		&nbsp;&nbsp;S:&nbsp;&nbsp;<select style="width: 35%;" id="second" name="second" onchange="sendvalue(document.getElementById('second'), this.value)">
		    <script>
				for(let i=0; i<60; i++) {
					document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
				}
			</script>
		</select>
</p>
<p class=p_style>12-Hour Clock:
<label class='switch'>
<input type="checkbox" id="switch12_24" hourtime12_24 onchange="sendfilecheck(document.getElementById('switch12_24'),this.checked)">
<span class="slider round"></span>
</label></p>
<p class=p_style>Time format :
<select style="width: 30%; float: right;" id="timefromt" name="option" onchange="sendvalue(document.getElementById('timefromt'), this.value)">
	<option value="1">MM/DD</option>
	<option value="2">DD/MM</option>
</select>
</p>
<p class=p_style>Show Temperature in Celsius
<label class='switch'>
<input type="checkbox" id="Celsius" onchange="sendfilecheck(document.getElementById('Celsius'),this.checked)">
<span class="slider round"></span>
</label>
</p>
<p class=p_style> Alarmclock Open
	<label class='switch'>
	<input type="checkbox" id="Alarmopen" onchange="sendfilecheck(document.getElementById('Alarmopen'),this.checked)">
	<span class="slider round"></span>
	</label></p>
    <p class=p_style>AlarmTime&nbsp;&nbsp;:&nbsp;&nbsp;
        <select style="width: 35%;" id="alarmhour" name="alarmhour" onchange="sendvalue(document.getElementById('alarmhour'), this.value)">
            <script>
				for(let i=0; i<24; i++) {
					document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
				}
			</script>
        </select>
		&nbsp;&nbsp;&nbsp;:&nbsp;&nbsp;&nbsp;
        <select style="width: 35%;" id="alarmminute" name="minute" onchange="sendvalue(document.getElementById('alarmminute'), this.value)">
           <script>
           	for(let i=0; i<60; i++) {
           		document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
           	}
           </script>
        </select>
    <!-- Additional settings can be added here -->
	</p>
</div>
<h2 style="text-align: center;color: #747b7f;">Light Setting</h2>
<div class="WiFi-settings">
	<p>RGB light setting</p>
	<p>Mode :
	<select style="text-align: center;width: 50%;" id="lightmode" name="option" onchange="sendvalue(document.getElementById('lightmode'),this.value)">
		<option value="0">True Off</option>
		<option value="1">Static</option>
		<option value="2">Breath</option>
		<option value="3">Rainbow</option>
	</select>
	<input type="color" id="colorPicker">
	</p>
	<form method="post" action="/ws2812" >
	<p >
		Brightness:
	<input  type='range' id='ws2812brightness' name='ledBrightness' min='2' max='255' onchange='Ws2812Brightness(this.value)'><br></p>
	<p>
		Speed:&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;     
		<input  type='range' id='ws2812speed' name='ledBrightness' min='2' max='65535' onchange='Ws2812Speed(this.value)'>
	</p>
	<p>
		Screen:&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;     
		<input  type='range' id='screen' name='ledBrightness' min='2' max='255' onchange='updateLEDBrightness(this.value)'>
	</p>
	</form>
</div>
<h2 style="text-align: center;color: #747b7f;">Night Mode Setting</h2>	
<div class="WiFi-settings">
	<p>
	Night Mode
	<label class='switch'>
	<input type="checkbox" id="Nightmode" onchange="sendfilecheck(document.getElementById('Nightmode'),this.checked)">
	<span class="slider round"></span>
	</label>
	</p><p>Start Time :&nbsp;&nbsp;
        <select style="width: 20%;" id="starttimeh" name="starttimeh" onchange="sendvalue(document.getElementById('starttimeh'), this.value)">
            <script>
				for(let i=0; i<24; i++) {
					document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
				}
			</script>
        </select>
        <select style="width: 20%;" id="starttimem" name="starttimem" onchange="sendvalue(document.getElementById('starttimem'), this.value)">
            <script>
				for(let i=0; i<60; i++) {
					document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
				}
			</script>
        </select></p>

		<p>Start Time :&nbsp;&nbsp;
		    <select style="width: 20%;" id="stoptimeh" name="stoptimeh" onchange="sendvalue(document.getElementById('stoptimeh'), this.value)">
		    <script>
				for(let i=0; i<24; i++) {
					document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
				}
			</script>
		    </select>
		    <select style="width: 20%;" id="stoptimem" name="stoptimem" onchange="sendvalue(document.getElementById('stoptimem'), this.value)">
		        <script>
		        	for(let i=0; i<60; i++) {
		        		document.write(`<option value="${i}">${i.toString().padStart(2,'0')}</option>`);
		        	}
		        </script>
		    </select>
		</p>
	<p>
	Night brightness:
	<br><br>
	<input type='range' id='NightBrightness' name='NightBrightness' min='2' max='99'  onchange="sendvalue(document.getElementById('NightBrightness'),this.value)"><br>
</p>
</div>
<div class="WiFi-settings">
<a href="/photo-setting"><button type="submit" >Theme animation update</button></a>
</div>
</body>
<script src="javascript.js"></script>
</html>)HTML";
