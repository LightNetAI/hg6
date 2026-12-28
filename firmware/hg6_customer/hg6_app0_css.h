/* Stock V1.0.9 style.css, extracted from app0.bin (gzip, 0x64322). */
static const char CSS_APP0[] PROGMEM = R"HTML(body {
  font-family: Helvetica, Arial, sans-serif;
  background-color: #000000;
  margin: 0;
  padding: 0;
  overflow-x: hidden !important; 
}
h1 {
  text-align: center;
  font-size: 32px;
  color: #444444;
  margin-top: 20px;
  margin-bottom: 20px;
}
.p_style{
	color: #4CAF50;
	font-weight: bold;
}
.centered-green {
    text-align: center;  /* å±ä¸­å¯¹é½ */
    color: #4CAF50;        /* ç»¿è²å­ä½ */
}
.centered-select {
    display: flex;       /* ä½¿ç¨å¼¹æ§çæ¨¡å */
    justify-content: center; /* æ°´å¹³å±ä¸­ */
    margin-top: 5px;   /* ä¸è¾¹è· */
}
.led-settings {
  background-color: #ffffff;
  margin: 5px;
  padding: 10px;
  border-radius: 10px;
  box-shadow: 0px 0px 10px rgba(0, 0, 0, 0.1);
}
.city-settings {
  background-color: #ffffff;
  margin: 20px;
  padding: 20px;
  border-radius: 10px;
  box-shadow: 0px 0px 10px rgba(0, 0, 0, 0.1);
}
.WiFi-settings {
  background-color: #ffffff;
  margin: 15px;
  padding: 15px;
  border-radius: 5px;
  box-shadow: 0px 0px 10px rgba(0, 0, 0, 0.1);
}
.key-settings {
  background-color: #ffffff;
  margin: 20px;
  padding: 20px;
  border-radius: 10px;
  box-shadow: 0px 0px 10px rgba(0, 0, 0, 0.1);
}
label {
  font-size: 18px;
  margin-right: 10px;
  color: #444444;
}

input[type="text"], input[type="password"] {
  font-size: 16px;
  padding: 8px;
  border-radius: 5px;
  border: none;
  background-color: #f2f2f2;
  margin-bottom: 10px;
  width: 95%;
}

input[type="range"] {
  -webkit-appearance: none;
  width: 100%;
  height: 15px;
  background-color: #f2f2f2;
  border-radius: 10px;
  outline: none;
  opacity: 0.7;
  -webkit-transition: opacity 0.2s;
  transition: opacity 0.2s;
}

input[type="range"]::-webkit-slider-thumb {
  -webkit-appearance: none;
  appearance: none;
  width: 25px;
  height: 25px;
  border-radius: 50%;
  background-color: #4CAF50;
  cursor: pointer;
}

input[type="range"]::-moz-range-thumb {
  width: 25px;
  height: 25px;
  border-radius: 50%;
  background-color: #4CAF50;
  cursor: pointer;
}
input[type="button"] {s
	width: 100%;
	font-size: 16px;
	background-color: #4CAF50;
	color: white;
	padding: 14px 20px;
	margin: 8px 0;
	border: none;
	border-radius: 4px;
	cursor: pointer;
}
select {
  font-size: 16px;
  padding: 8px;
  border-radius: 5px;
  border: none;
  background-color: #f2f2f2;
  margin-bottom: 10px;
  width: 80%;
}
select2 {
  font-size: 16px;
  padding: 8px;
  border-radius: 5px;
  border: none;
  background-color: #f2f2f2;
  margin-bottom: 10px;
  margin-right: 0;
  width: 30%;
}
button[type="button"] {
	width: 100%;
	font-size: 16px;
	background-color: #4CAF50;
	color: white;
	padding: 14px 20px;
	margin: 8px 0;
	border: none;
	border-radius: 4px;
	cursor: pointer;
}
button[type="submit"] {
	width: 100%;
	font-size: 16px;
	background-color: #4CAF50;
	color: white;
	padding: 14px 20px;
	margin: 8px 0;
	border: none;
	border-radius: 4px;
	cursor: pointer;
}
button[type="System"] {
	width: 100%;
	font-size: 16px;
	background-color: #ffcc13;
	color: white;
	padding: 14px 20px;
	margin: 8px 0;
	border: none;
	border-radius: 4px;
	cursor: pointer;
}
input[type="submit"] {
	width: 100%;
	background-color: #4CAF50;
	font-size: 16px;
	color: white;
	padding: 14px 20px;
	margin: 8px 0;
	border: none;
	border-radius: 4px;
	cursor: pointer;
}
p {
	display: flex;
	justify-content: space-between;
	align-items: center;
}
.switch {
  position: relative;
  display: inline-block;
  width: 50px;
  height: 24px;
  float: right;
}
.switch input {
  opacity: 0;
  width: 0;
  height: 0;
}
.slider {
  position: absolute;
  cursor: pointer;
  top: 0;
  left: 0;
  right: 0;
  bottom: 0;
  background-color: #ccc;
  -webkit-transition: .4s;
  transition: .4s;
  border-radius: 34px;
}
.slider:before {
  position: absolute;
  content: "";
  height: 20px;
  width: 20px;
  left: 4px;
  bottom: 2px;
  background-color: white;
  -webkit-transition: .4s;
  transition: .4s;
  border-radius: 50%;
}
input:checked + .slider {
  background-color: #4CAF50;
}
input:focus + .slider {
  box-shadow: 0 0 1px #4CAF50;
}

input:checked + .slider:before {
  -webkit-transform: translateX(20px);
  -ms-transform: translateX(20px);
  transform: translateX(20px);
}
.slider.round {
  border-radius: 20px;
}
.slider.round:before {
  border-radius: 50%;
}
.file-upload {
  display: inline-block;
  position: relative;
  overflow: hidden;
  border-radius: 4px;
  background-color: #f1f1f1;
  padding: 6px 12px;
  cursor: pointer;
  font-size: 14px;
  color: #555;
}

/* åºå®ä¸ºææºæ ·å¼çå¸å± */
html {
  background-color: #000;
}

body {
  width: 375px;               /* iPhone å®½åº¦ */
  max-width: 375px;
  min-width: 375px;
  margin: 0 auto;
  background-color: #000000;
  box-sizing: border-box;
}
@media (min-width: 768px) {
  body {
    transform: scale(1.3);
    transform-origin: top center;
  }
})HTML";
