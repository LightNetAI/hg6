/* Stock V1.0.9 javascript.js, extracted from app0.bin (gzip, 0x655BD). */
static const char JS_APP0[] PROGMEM = R"HTML(	
		function restartESP() {
            fetch('/restart').then(() => {
                alert('system will restart now!');
            });
        }

		function sendfilecheck(filecheck,isChecked) {
		var xhttp = new XMLHttpRequest();
		var params = "/"+filecheck.id +"?getstate=" + (isChecked ? "1" : "0");
		xhttp.open("GET", params, true);
		xhttp.send();
		}
		function sendvalue(filecheck,isValue) {
		var xhttp = new XMLHttpRequest();
		var params = "/"+filecheck.id +"?getstate=" + isValue;
		xhttp.open("GET", params, true);
		xhttp.send();
		}
 		
				
		function updateLEDBrightness(value) {
		var xhttp = new XMLHttpRequest();
		xhttp.open("GET", "/updateLEDBrightness?ledBrightness=" + value, true);
		xhttp.send();
		}
		function Ws2812Brightness(value) {
		var xhttp = new XMLHttpRequest();
		xhttp.open("GET", "/Ws2812?ledBrightness=" + value, true);
		xhttp.send();
		}
		function Ws2812Speed(value) {
		var xhttp = new XMLHttpRequest();
		xhttp.open("GET", "/Ws2812Speed?speed=" + value, true);
		xhttp.send();
		}

	function setSelectedOption(value,inputid) {
		const selectElement = document.getElementById(inputid);
		selectElement.value = value;
	}
	function updateCheckboxStatus(status,inputId) {
		const checkbox = document.getElementById(inputId);
		checkbox.checked = status;
	}
	function updatetext(status,inputId) {
		const text = document.getElementById(inputId);
		text.value = status;
	}
	function updaterange(status,inputId) {
		const range = document.getElementById(inputId);
		range.value = status;
	}
	function fetchselece(num,inputid) {
		const xhr = new XMLHttpRequest();
		xhr.open("GET", "/home?num="+num, true); // Replace with your ESP8266 endpoint
		xhr.onreadystatechange = function() {
			if (xhr.readyState === XMLHttpRequest.DONE) {
				if (xhr.status === 200) {
					setSelectedOption(xhr.responseText,inputid);
				} else {
					console.error("Error fetching data from ESP8266");
				}
			}
		};
		xhr.send();
	}

	function fetchCheckboxStatus(num,inputId) {
		const xhr = new XMLHttpRequest();
		xhr.open("GET", "/home?num="+num, true); // Replace with your ESP8266 endpoint
		xhr.onreadystatechange = function() {
			if (xhr.readyState === XMLHttpRequest.DONE) {
				if (xhr.status === 200) {
					updateCheckboxStatus(xhr.responseText === "true",inputId);
				} else {
					console.error("Error fetching checkbox status from ESP8266");
				}
			}
		};
		xhr.send();
	}

	function fetchtextStatus(num,inputId) {
		const xhr = new XMLHttpRequest();
		xhr.open("GET", "/home?num="+num, true); // Replace with your ESP8266 endpoint
		xhr.onreadystatechange = function() {
			if (xhr.readyState === XMLHttpRequest.DONE) {
				if (xhr.status === 200) {
					updatetext(xhr.responseText,inputId);
				} else {
					console.error("Error fetching checkbox status from ESP8266");
				}
			}
		};
		xhr.send();
	}

	function fetrangStatus(num,inputId) {
		const xhr = new XMLHttpRequest();
		xhr.open("GET", "/home?num="+num, true); // Replace with your ESP8266 endpoint
		xhr.onreadystatechange = function() {
			if (xhr.readyState === XMLHttpRequest.DONE) {
				if (xhr.status === 200) {
					updaterange(xhr.responseText,inputId);
				} else {
					console.error("Error fetching checkbox status from ESP8266");
				}
			}
		};
		xhr.send();
	}

	window.addEventListener("load", function() {
		setTimeout(() => {fetchselece(1,'display');}, 0);//0-2
		setTimeout(() => {fetchselece(2,'themeselect');}, 1);//0-9
		setTimeout(() => {fetchselece(3,'giflist');}, 2);//0-5
		setTimeout(() => {fetchselece(4,'year');}, 3);//0-99
		setTimeout(() => {fetchselece(5,'month');}, 4);//1-12
		setTimeout(() => {fetchselece(6,'day');}, 5);//1-31
		setTimeout(() => {fetchselece(7,'Hour');}, 6);//0-23
		setTimeout(() => {fetchselece(8,'minute');},7);	//0-59
		setTimeout(() => {fetchselece(9,'second');}, 8);//0-59
		setTimeout(() => {fetchCheckboxStatus(10,'switch12_24');}, 9);	
		setTimeout(() => {fetchCheckboxStatus(11,'timefromt');}, 10);	
		setTimeout(() => {fetchCheckboxStatus(12,'Celsius');}, 11);	
		setTimeout(() => {fetchCheckboxStatus(13,'Alarmopen');}, 12);	
		setTimeout(() => {fetchselece(14,'alarmhour');}, 13);	
		setTimeout(() => {fetchselece(15,'alarmminute');}, 15);
		setTimeout(() => {fetchselece(16,'lightmode');}, 16);
		
		setTimeout(() => {fetrangStatus(17,'ws2812brightness');}, 17);
		setTimeout(() => {fetrangStatus(18,'ws2812speed');}, 18);
		setTimeout(() => {fetrangStatus(19,'screen');}, 19);
		setTimeout(() => {fetchCheckboxStatus(20,'Nightmode');},20);
		setTimeout(() => {fetchselece(21,'starttimeh');}, 21);
		setTimeout(() => {fetchselece(22,'starttimem');}, 22);
		setTimeout(() => {fetchselece(23,'stoptimeh');}, 23);
		setTimeout(() => {fetchselece(24,'stoptimem');}, 24);
		setTimeout(() => {fetrangStatus(25,'NightBrightness');}, 25);

	});


	let lastSentTime0 = 0;
	const colorPicker0 = document.getElementById('colorPicker0');
	colorPicker0.addEventListener('input', sendColor0);
	function sendColor0() {
		const currentTime = new Date().getTime();
		 if (currentTime - lastSentTime0 > 200) {
			 lastSentTime0=currentTime;
		var color = colorPicker0.value;
		var r = parseInt(color.substr(1, 2), 16);
		var g = parseInt(color.substr(3, 2), 16);
		var b = parseInt(color.substr(5, 2), 16);
		var url = '/sendColor0?r=' + r + '&g=' + g + '&b=' + b+'&n=0';
		var xhr = new XMLHttpRequest();
		xhr.open("GET", url, true);
		xhr.send();
		}
	}
	
	
	function uploadOTA() {
	    const fileInput = document.getElementById('otaFile');
	    if (fileInput.files.length === 0) {
	        alert("Please select a .bin file!");
	        return;
	    }
	
	    const file = fileInput.files[0];
	    const filename = file.name;
	
	    // åç«¯é¢æ ¡éª
	    if (!filename.includes("HG6")) {
	        alert("Invalid file name! Must contain 'HG6'.");
	        return;
	    }
	
	    const formData = new FormData();
	    formData.append("update", file);
	
	    const xhr = new XMLHttpRequest();
	    xhr.open("POST", "/update_ota", true);
	
	    // è¿åº¦æ¡é»è¾
	    xhr.upload.addEventListener("progress", (evt) => {
	        if (evt.lengthComputable) {
	            const per = Math.round((evt.loaded / evt.total) * 100);
	            document.getElementById('prg_bar').style.width = per + "%";
	            document.getElementById('prg_text').innerHTML = "Uploading: " + per + "%";
	        }
	    });
	
	    xhr.onload = () => {
	        if (xhr.status === 200) {
	            document.getElementById('prg_text').innerHTML = "Update Success! Rebooting...";
	            alert("Update Successful! The clock is restarting.");
	        } else {
	            alert("Update Failed. Status: " + xhr.status);
	        }
	    };
	
	    xhr.send(formData);
	}


		
		
		)HTML";
